#include "cut_io.hpp"
#include "../../document/mask_relocation.hpp"
#include "labels.hpp"
#include <algorithm>
#include <limits>

namespace retas::studio {
namespace {
using Point=TimelinePoint;
using Cells=std::vector<ScoreCell>;
void ensure(bool ok,const char* message="timing.badMove") {
    if(!ok)throw std::invalid_argument(message);
}
std::size_t hold_start(const Cells& cells,std::size_t frame) {
    while(frame && !(cells[frame].marker&9))--frame;
    return frame;
}
std::size_t hold_end(const Cells& cells,std::size_t frame) {
    while(frame+1<cells.size() && !(cells[frame+1].marker&9))++frame;
    return frame;
}
struct Route {
    DrawingId id{};
    std::optional<ScoreBank> bank;
    std::string track,number,name;
    std::int32_t position{};
    explicit Route(const Drawing& d):id(d.id),bank(d.bank),track(d.track),number(d.number),name(d.name),position(d.position){}
    void set(Drawing& d)const {
        d.bank=bank;d.track=track;d.number=number;d.name=name;d.position=position;
    }
};
struct Names {
    std::set<unsigned> taken;
    std::set<std::string> files;
    std::int32_t last{};
    unsigned width{},next{1};
    void reserve(const std::string& text) {
        if(auto n=drawing_number(text))taken.insert(*n);
    }
    void include(const Drawing& d) {
        reserve(d.number);
        files.insert(ascii_lower(d.name));
        last=std::max(last,d.position);
        const auto stem=utf8(path_of(d.name).stem());
        const auto start=stem.find_last_not_of("0123456789")+1;
        if(start<stem.size() && stem[start]=='0' && stem.size()-start<=8)
            width=std::max(width,unsigned(stem.size()-start));
    }
    Route allocate(const Drawing& d,ScoreBank bank,const std::string& track) {
        Route out(d);
        out.track=track;out.bank=bank;
        auto ext=utf8(path_of(d.name).extension());
        for(;;++next) {
            ensure(next<100000000 && last<INT_MAX,"film.need_number");
            if(taken.contains(next))continue;
            auto label=std::to_string(next);
            auto file=track+std::string(width>label.size()?width-label.size():0,'0')+label+ext;
            if(!files.insert(ascii_lower(file)).second)continue;
            taken.insert(next++);
            out.number=std::move(label);out.name=std::move(file);out.position=++last;
            return out;
        }
    }
};
} // namespace

DrawingId DraftLane::at(std::size_t f)const {
    auto it=keys.upper_bound(f);
    return it==keys.begin()?0:std::prev(it)->second;
}
struct Project::TimingChange final:ScoreAttachment {
    ScoreBank bank{};
    std::vector<DraftLane> before,after;
    std::vector<Route> original,moved;
    std::vector<Drawing> copies;
    std::set<std::size_t> touched;
    std::vector<TimelineSpan> transfers;
};
void Project::changed_timing() {
    ++timing_revision_;
    ++light_revision_;
    ++display_epoch_;
}
std::size_t Project::timeline_tracks() const {
    return sheet_?sheet_->data().derived_layers.size()+drafts_.size():0;
}
bool Project::pending_relocations() const {
    return !withdrawn_.empty() || std::ranges::any_of(drawings_,[](const auto& d){return d.relocating;});
}
bool Project::track_locked(ScoreBank bank,std::size_t row) const {
    if(!sheet_ || sheet_locked() || row>=timeline_tracks())return true;
    auto count=sheet_->data().derived_layers.size();
    return row<count?sheet_->protection().locked(bank,row):drafts_.at(row-count).locked;
}
void Project::lock_sheet(bool on) {
    if(!sheet_ || sheet_locked()==on)return;
    auto p=sheet_->protection();p.sheet=on;sheet_->protect(std::move(p));changed_timing();
}
void Project::lock_track(ScoreBank bank,std::size_t row,bool on) {
    ensure(sheet_ && row<timeline_tracks(),"xsheet.outside");
    ensure(!sheet_locked(),"timing.lockedSheet");
    if(track_locked(bank,row)==on)return;
    auto count=sheet_->data().derived_layers.size();
    if(row>=count)drafts_.at(row-count).locked=on;
    else {
        auto p=sheet_->protection();
        if(on)p.tracks.emplace(bank,row);
        else p.tracks.erase({bank,row});
        sheet_->protect(std::move(p));
    }
    changed_timing();
}
std::size_t Project::add_draft(std::string name) {
    ensure(sheet_ && !sheet_locked(),"timing.lockedSheet");
    ensure(!name.empty() && name.size()<=255 && !std::ranges::any_of(name,[](unsigned char c){return c<32;}) &&
           drafts_.size()<score_max_layers && std::ranges::find(drafts_,name,&DraftLane::name)==drafts_.end(),
           "timing.draftName");
    auto step=std::make_shared<TimingChange>();
    step->after=drafts_;
    step->after.push_back({std::move(name)});
    step->touched.insert(timeline_tracks());
    commit_timing(std::move(step),{});
    return timeline_tracks()-1;
}
void Project::show_draft(std::size_t row,bool visible) {
    ensure(sheet_ && !sheet_locked(),"timing.lockedSheet");
    auto& lane=drafts_.at(row-sheet_->data().derived_layers.size());
    if(lane.visible!=visible){lane.visible=visible;changed_timing();}
}
void Project::remove_draft(std::size_t row) {
    ensure(sheet_ && !track_locked(ScoreBank::Derived,row),"timing.lockedTrack");
    const auto count=sheet_->data().derived_layers.size();
    ensure(row>=count && row<timeline_tracks());
    auto step=std::make_shared<TimingChange>();
    step->after=drafts_;
    step->after.erase(step->after.begin()+(row-count));
    step->touched.insert(row);
    commit_timing(std::move(step),{});
}
bool Project::set_draft(std::size_t row,std::size_t frame,DrawingId id) {
    ensure(sheet_ && !track_locked(ScoreBank::Derived,row),"timing.lockedTrack");
    const auto count=sheet_->data().derived_layers.size();
    ensure(row>=count && row<timeline_tracks() && frame<std::size_t(sheet_->data().general.frame_count));
    ensure(!id || !drawing(id).pinned,"film.pinned");
    auto step=std::make_shared<TimingChange>();
    step->after=drafts_;
    step->after[row-count].keys[frame]=id;
    if(step->after==drafts_)return false;
    step->touched.insert(row);
    commit_timing(std::move(step),{});
    return true;
}
bool Project::mark_blank(ScoreBank bank,std::size_t row,std::size_t f) {
    ensure(sheet_ && !sheet_locked(),"timing.lockedSheet");
    if(row>=sheet_->data().derived_layers.size())return set_draft(row,f,0);
    return set_exposure(*sheet_,bank,row,f,{Mark::Blank,{}},encoding());
}
bool Project::draft_only(DrawingId id) const {
    if(!sheet_ || !std::ranges::any_of(drafts_,[&](const auto& draft){
        return std::ranges::any_of(draft.keys,[&](auto& key){return key.second==id;});
    }))return false;
    for(auto bank:{ScoreBank::Primary,ScoreBank::Derived}) {
        auto& rows=layers(sheet_->data(),bank);
        for(std::size_t r=0;r<rows.size();++r)
            for(std::size_t f=0;f<rows[r].cells.size();++f)
                if((rows[r].cells[f].marker&1) && resolve(bank,r,f)==id)return false;
    }
    return true;
}

TimelineMove Project::plan_move(ScoreBank bank,const std::set<TimelinePoint>& selection,TimelinePoint origin,
                                TimelinePoint target,bool copy) const {
    ensure(sheet_ && !sheet_locked(),"timing.lockedSheet");
    auto& rows=layers(sheet_->data(),bank);
    const auto native=rows.size(),length=std::size_t(sheet_->data().general.frame_count);
    const auto height=timeline_tracks();
    ensure(origin.first<height && target.first<height && origin.second<length && target.second<length);
    TimelineMove plan{bank,copy,false,{},sheet_->content_revision(),mapping_generation_,timing_revision_};
    const auto dx=long(target.second)-long(origin.second),dy=long(target.first)-long(origin.first);
    if(!dx && !dy)return plan;
    auto block=[&](TimelinePoint point)->std::optional<TimelineSpan>{
        auto [row,f]=point;
        ensure(row<height && f<length);
        std::size_t begin,end;
        DrawingId id{};
        if(row<native) {
            const auto& cells=rows[row].cells;
            begin=hold_start(cells,f);
            if(!(cells[begin].marker&1))return {};
            end=hold_end(cells,f);
            id=resolve(bank,row,begin).value_or(0);
        } else {
            const auto& keys=drafts_[row-native].keys;
            auto next=keys.upper_bound(f);
            if(next==keys.begin())return {};
            auto it=std::prev(next);id=it->second;
            if(!id)return {};
            begin=it->first;end=next==keys.end()?length-1:std::min(length-1,next->first-1);
        }
        const auto dest=long(row)+dy,at=long(begin)+dx;
        ensure(dest>=0 && dest<long(height) && at>=0 && long(end)+dx<long(length),"timing.outside");
        ensure(!track_locked(bank,std::size_t(dest)) && (copy || !track_locked(bank,row)),"timing.lockedTrack");
        ensure(id || (!copy && dest==long(row)),"timing.needFilm");
        return TimelineSpan{{row,begin},{std::size_t(dest),std::size_t(at)},end-begin+1,id};
    };
    auto over=block(origin);
    ensure(bool(over),"timing.needFilm");
    auto in=selection.lower_bound(over->source);
    const bool grouped=in!=selection.end() && in->first==origin.first &&
                       in->second<over->source.second+over->count;
    std::set<TimelinePoint> moved;
    if(grouped) {
        for(auto it=selection.begin();it!=selection.end();) {
            auto piece=block(*it);
            if(!piece){++it;continue;}
            plan.spans.push_back(*piece);
            it=selection.lower_bound({piece->source.first,piece->source.second+piece->count});
        }
    } else plan.spans.push_back(*over);
    if(!copy)for(const auto& part:plan.spans)for(std::size_t i=0;i<part.count;++i)
        moved.emplace(part.source.first,part.source.second+i);
    for(const auto& piece:plan.spans) {
        auto [row,at]=piece.target;
        if(row<native) {
            auto holding=bool(rows[row].cells[hold_start(rows[row].cells,at)].marker&1);
            for(std::size_t n=0;n<piece.count;++n) {
                auto mark=rows[row].cells[at+n].marker;
                if(mark&9)holding=bool(mark&1);
                if((holding || (mark&6)) && !moved.contains({row,at+n}))plan.overwrite=true;
            }
        } else for(std::size_t n=0;n<piece.count;++n)
            if(drafts_[row-native].at(at+n) && !moved.contains({row,at+n}))plan.overwrite=true;
    }
    return plan;
}
void Project::mark_location(Drawing& d) {
    const auto& old=d.document->path;
    d.relocating=!old.empty() && (utf8(old.filename())!=d.name ||
        (d.bank && old.parent_path().filename()!=path_of(d.track)));
    d.pending_registration=d.relocating || old.empty();
}
void Project::apply_timing(const TimingChange& change,bool forward) {
    auto next=forward?change.after:change.before;
    for(auto& draft:next) {
        auto previous=std::ranges::find(drafts_,draft.name,&DraftLane::name);
        if(previous!=drafts_.end()) {
            draft.locked=previous->locked;
            draft.visible=previous->visible;
        }
    }
    const auto& from=forward?change.original:change.moved;
    const auto& to=forward?change.moved:change.original;
    auto address=[](const auto& d) {
        return MaskRelocation::Address{d.bank?int(*d.bank):-1,d.track,d.name};
    };
    if(!from.empty()) {
        MaskRelocation links;
        for(std::size_t i=0;i<from.size();++i)
            links.moves.emplace(address(from[i]),address(to[i]));
        std::set<Document*> seen;
        auto prepare=[&](const Drawing& d) {
            if(!d.pinned && !d.reference_only && seen.insert(d.document.get()).second)
                links.prepare(*d.document);
        };
        for(const auto& d:drawings_)prepare(d);
        for(const auto& d:change.copies)prepare(d);
        links.apply();
    }
    for(const auto& location:to) {
        auto& d=const_cast<Drawing&>(drawing(location.id));
        location.set(d);
        mark_location(d);
    }
    std::set<MaskRelocation::Address> mask_inputs;
    if(!forward && !change.copies.empty()) {
        for(const auto& d:drawings_)if(d.document && !d.pinned)
            for(const auto& layer:d.document->data.layers)
                if(const auto& link=layer.appearance.mask_source;link && link->kind==MaskSource::Kind::Drawing)
                    mask_inputs.insert({link->bank,link->track,link->drawing});
    }
    for(const auto& added:change.copies) {
        auto it=std::ranges::find(drawings_,added.id,&Drawing::id);
        if(forward) {
            if(it!=drawings_.end())continue;
            if(auto removed=withdrawn_.extract(added.id);!removed.empty()) {
                drawings_.push_back(std::move(removed.mapped()));
            } else {
                drawings_.push_back(added);
                auto& d=drawings_.back();
                d.document->path.clear();
                d.registration.reset();
                d.pending_registration=true;
                d.relocating=!root_.empty() && !sheet_path_.empty();
            }
        } else if(it!=drawings_.end()) {
            // Undo must not discard subsequent artwork or break a reference
            // made on another panel since this independent copy was created.
            if(it->document->modified() || local_.contains(it->id) || mask_inputs.contains(address(*it)) ||
               std::ranges::any_of(versions_,[&](auto& v){return v.owner==it->id || v.image==it->id;}) ||
               std::ranges::any_of(manual_,[&](auto& r){return r.id==it->id;}) ||
               std::ranges::any_of(local_,[&](auto& item){return std::ranges::any_of(item.second,[&](auto& r){return r.id==it->id;});}))
                continue;
            if(!it->document->path.empty())withdrawn_.insert_or_assign(it->id,*it);
            if(active_==it->id)active_=0;
            drawings_.erase(it);
        }
    }
    if(!active_ && !drawings_.empty())active_=drawings_.front().id;
    if(!change.moved.empty() || !change.copies.empty())++mapping_generation_;
    drafts_.swap(next);
    // Stage choices are view state. Carry only those whose actual film
    // moved, leaving decisions made since the edit intact on undo/redo.
    if(!displays_.empty()) {
        decltype(displays_) carried;
        for(const auto& span:change.transfers) {
            auto origin=forward?span.source:span.target;
            auto dest=forward?span.target:span.source;
            auto it=displays_.find(origin);
            if(it==displays_.end() || it->second.owner!=span.drawing ||
               resolve(ScoreBank::Derived,dest.first,dest.second)!=span.drawing)continue;
            auto node=displays_.extract(it);
            node.key()=dest;
            node.mapped().track=dest.first;
            node.mapped().first=dest.second;
            node.mapped().last=dest.second+span.count-1;
            carried.insert(std::move(node));
        }
        for(const auto& [at,_]:carried)displays_.erase(at);
        displays_.merge(carried);
        check_displays();
    }
    changed_timing();
}
void Project::commit_timing(std::shared_ptr<TimingChange> step,std::optional<std::vector<ScoreLayer>> native) {
    step->before=drafts_;
    check_displays();
    drawings_.reserve(drawings_.size()+step->copies.size());
    bool changed=false;
    if(native) {
        const auto& current=layers(sheet_->data(),step->bank);
        auto first=current.size(),last=std::size_t{},from=std::size_t(sheet_->data().general.frame_count),to=std::size_t{};
        for(auto row:step->touched)if(row<current.size()) {
            const auto& next=native->at(row).cells;
            for(std::size_t f=0;f<next.size();++f)if(next[f]!=current[row].cells[f]) {
                first=std::min(first,row);last=std::max(last,row);from=std::min(from,f);to=std::max(to,f);
            }
        }
        if(first<current.size()) {
            std::vector<Cells> patch;
            for(auto row=first;row<=last;++row) {
                const auto& cells=native->at(row).cells;
                patch.emplace_back(cells.begin()+from,cells.begin()+to+1);
            }
            changed=sheet_->replace_exposures(step->bank,first,from,patch);
        }
    }
    sheet_->attach_edit(step,!changed);
    apply_timing(*step,true);
}
bool Project::replay_timing(bool redo) {
    if(!sheet_ || !(redo?sheet_->can_redo():sheet_->can_undo()))return false;
    auto step=std::dynamic_pointer_cast<const TimingChange>(sheet_->attachment(redo));
    if(step) {
        for(auto t:step->touched)
            if(t<timeline_tracks())ensure(!track_locked(step->bank,t),"timing.lockedTrack");
        drawings_.reserve(drawings_.size()+step->copies.size());
    }
    if(redo)sheet_->redo();
    else sheet_->undo();
    if(step)apply_timing(*step,redo);
    return true;
}

bool Project::move_films(const TimelineMove& input,bool replace) {
    if(input.spans.empty())return false;
    ensure(sheet_ && sheet_->content_revision()==input.sheet && mapping_generation_==input.mappings &&
           input.timeline==timing_revision_,"timing.stale");
    std::set<TimelinePoint> selected;
    for(const auto& p:input.spans)selected.insert(p.source);
    auto plan=plan_move(input.bank,selected,input.spans.front().source,input.spans.front().target,input.copy);
    if(plan.overwrite && !replace)return false;
    auto step=std::make_shared<TimingChange>();
    step->bank=input.bank;
    const auto& rows=layers(sheet_->data(),input.bank);
    const auto n=rows.size(),length=std::size_t(sheet_->data().general.frame_count);
    auto physical=[&](std::size_t row){
        auto name=decode_native_preference_text(rows[row].name,encoding());
        if(production_)name=production_->catalog_track(row,name);
        (void)cut_io::component(name);
        return name;
    };
    std::map<DrawingId,std::size_t> uses,departures;
    std::set<DrawingId> migrating;
    for(auto& span:plan.spans) {
        if(!plan.copy)step->touched.insert(span.source.first);
        step->touched.insert(span.target.first);
        if(span.target.first<n && span.drawing) {
            const auto& d=drawing(span.drawing);
            if(span.source.first!=span.target.first && (d.bank!=input.bank || d.track!=physical(span.target.first))) {
                migrating.insert(d.id);
                if(!plan.copy)++departures[d.id];
            }
        }
    }
    if(!migrating.empty()) {
        for(auto bank:{ScoreBank::Primary,ScoreBank::Derived}) {
            const auto& table=layers(sheet_->data(),bank);
            for(std::size_t row=0;row<table.size();++row)
                for(std::size_t f=0;f<table[row].cells.size();++f)if(table[row].cells[f].marker&1) {
                    auto id=resolve(bank,row,f);
                    if(id && migrating.contains(*id))++uses[*id];
                }
        }
        for(const auto& draft:drafts_)
            for(auto [_,id]:draft.keys)if(migrating.contains(id))++uses[id];
    }
    // The numbering pool includes unexposed films and unresolved handwritten
    // labels. Reserve all destinations before changing any source identity.
    std::map<std::string,Names> numbers;
    auto catalog=[&](const std::string& name)->Names&{
        auto [slot,first]=numbers.try_emplace(ascii_lower(name));
        auto& pool=slot->second;
        if(first) {
            for(auto& item:drawings_)
                if(!item.pinned && (!item.bank || item.bank==input.bank) &&
                   ascii_lower(item.track)==slot->first)pool.include(item);
            for(std::size_t row=0;row<n;++row) {
                if(rows[row].name.empty() || ascii_lower(physical(row))!=slot->first)continue;
                for(const auto& cell:rows[row].cells)
                    if(cell.marker&1)pool.reserve(exposure(cell,encoding()).label);
            }
            for(auto& [binding,id]:mappings_)
                if(binding.bank==input.bank && binding.track<n && ascii_lower(physical(binding.track))==slot->first)
                    pool.reserve(binding.label);
        }
        return pool;
    };
    auto rewritten=rows;
    step->after=drafts_;
    // Split a destination hold at its right boundary before writing. Its
    // unselected suffix must keep showing the previous destination image.
    for(auto& span:plan.spans) {
        const auto [row,pos]=span.target;
        const auto end=pos+span.count;
        if(end>=length)continue;
        if(row>=n)step->after[row-n].keys[end]=drafts_[row-n].at(end);
        else if(!(rows[row].cells[end].marker&9)) {
            const auto& previous=rows[row].cells[hold_start(rows[row].cells,end)];
            auto& cell=rewritten[row].cells[end];
            cell.marker=(cell.marker&~15u)|((previous.marker&1)?1:8);
            cell.label=previous.label;
        }
    }
    auto clear_draft=[&](std::size_t row,std::size_t at,std::size_t count) {
        auto& keys=step->after.at(row-n).keys;
        keys.erase(keys.lower_bound(at),keys.lower_bound(at+count));
    };
    if(!plan.copy)for(const auto& span:plan.spans) {
        const auto [row,pos]=span.source;
        if(row>=n) {
            clear_draft(row,pos,span.count);
            step->after[row-n].keys[pos]=0;
        } else for(std::size_t f=pos;f<pos+span.count;++f) {
            auto& cell=rewritten[row].cells[f];
            cell.marker=(cell.marker&~15u)|(f==pos?8:0);
            cell.label={};
        }
    }
    std::map<std::pair<DrawingId,std::string>,Route> destinations;
    std::set<DrawingId> relocated;
    Project scratch;
    scratch.options_=options_;
    for(const auto& span:plan.spans) {
        auto [from,offset]=span.source;
        auto [row,pos]=span.target;
        auto id=span.drawing;
        std::string label;
        if(id) {
            const auto& d=drawing(id);
            const auto target=row<n?physical(row):d.track;
            const bool different=row<n && (d.bank!=input.bank || d.track!=target) && row!=from;
            if(different || plan.copy) {
                if(row>=n)ensure(d.bank.has_value(),"timing.needFilm");
                const auto bank=row<n?input.bank:*d.bank;
                auto key=std::pair{id,target};
                auto prior=destinations.find(key);
                if(prior==destinations.end()) {
                    auto route=catalog(target).allocate(d,bank,target);
                    if(!plan.copy && departures[id] && uses[id]==departures[id] && relocated.insert(id).second) {
                        step->original.emplace_back(d);
                        step->moved.push_back(route);
                    } else {
                        scratch.append(d.document->data,{},route.name);
                        auto& copy=scratch.drawings_.back();
                        route.id=copy.id;
                        route.set(copy);
                        copy.reference_only=d.reference_only;
                        copy.source_image=d.source_image;
                        copy.ink_source=d.ink_source;
                        copy.saved_preview=d.saved_preview;
                        copy.pending_registration=true;
                        step->copies.push_back(std::move(copy));
                    }
                    prior=destinations.emplace(key,std::move(route)).first;
                }
                id=prior->second.id;
                label=prior->second.number;
            } else if(from>=n)label=d.number;
        }
        if(row>=n) {
            clear_draft(row,pos,span.count);
            step->after[row-n].keys[pos]=id;
            continue;
        }
        if(!plan.copy && input.bank==ScoreBank::Derived && from<n && id && id==span.drawing)
            step->transfers.push_back(span);
        auto& dest=rewritten[row].cells;
        for(std::size_t i=0;i<span.count;++i) {
            auto& cell=dest[pos+i];
            if(from<n) {
                const auto& old=rows[from].cells[offset+i];
                cell.marker=(cell.marker&~15u)|(old.marker&15);
                cell.label=old.label;
            } else {
                cell.marker=(cell.marker&~15u)|(i?0:1);
                cell.label={};
            }
        }
        if(!label.empty()) {
            auto bytes=encode_native_preference_text(label,encoding());
            ensure(bytes.size()<=8,"film.need_number");
            dest[pos].label={};
            std::copy(bytes.begin(),bytes.end(),dest[pos].label.begin());
        } else ensure(from<n,"film.need_number");
    }
    if(production_ && input.bank==ScoreBank::Derived) {
        auto grid=production_->progress(sheet_->data(),encoding());
        for(auto row:step->touched)if(row<n)
            for(std::size_t f=0;f<length;++f)if(rows[row].cells[f]!=rewritten[row].cells[f])
                if(auto* assignment=grid.at(row,f);assignment && assignment->locked)
                    throw std::invalid_argument("work.locked_native_number");
    }
    commit_timing(std::move(step),std::move(rewritten));
    return true;
}
} // namespace retas::studio
