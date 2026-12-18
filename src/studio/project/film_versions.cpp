#include "retas/studio/project.hpp"
#include <algorithm>
#include <stdexcept>

namespace retas::studio {
namespace {
bool single_line(std::string_view name) {
    return name.size()<=1024 && name.find_first_of("\0\r\n",0,3)==name.npos;
}
}
const FilmVersion* Project::film_version(std::string_view id) const {
    auto it=std::ranges::find(versions_,id,&FilmVersion::id);
    return it==versions_.end()?nullptr:&*it;
}
const FilmVersion* Project::main_version(DrawingId owner,FilmStage stage) const {
    for(const auto& record:versions_)
        if(record.owner==owner && record.stage==stage && record.primary)return &record;
    return nullptr;
}
void Project::repair_primary(DrawingId owner,FilmStage stage) {
    if(main_version(owner,stage))return;
    for(auto& record:versions_)
        if(record.owner==owner && record.stage==stage) {
            record.primary=true;
            break;
        }
}
void Project::versions_changed() {
    ++version_revision_;
    // Publication of assignments and of the immutable image data must be
    // atomic with the other cut metadata, including on a slow autosave.
    ++light_revision_;
}
std::string Project::bind_film(DrawingId owner,DrawingId image,FilmStage stage) {
    if(owner==image || !assignable_stage(stage) || drawing(owner).pinned)
        throw std::invalid_argument("versions.invalid");
    (void)drawing(image);
    for(const auto& record:versions_)
        if(record.owner==owner && record.image==image && record.stage==stage)return record.id;
    auto id=Production::new_id();
    versions_.push_back({id,owner,image,stage,!main_version(owner,stage)});
    versions_changed();
    return id;
}
std::string Project::bind_image(DrawingId owner,FilmStage stage,std::string name,
                                std::shared_ptr<const Bytes> cel) {
    if(!cel || cel->empty() || !assignable_stage(stage) || drawing(owner).pinned ||
       name.empty() || !single_line(name) || name.find_first_of("/\\")!=name.npos)
        throw std::invalid_argument("versions.invalid");
    auto data=decode_cel(*cel);
    auto id=Production::new_id();
    FilmVersion record{id,owner,0,stage,!main_version(owner,stage)};
    Version frozen{"version/"+id,1,std::move(cel)};
    versions_.reserve(versions_.size()+1);
    append(std::move(data),{},std::move(name));
    auto& d=drawings_.back();
    d.reference_only=true;
    d.pinned=std::move(frozen);
    record.image=d.id;
    versions_.push_back(std::move(record));
    versions_changed();
    return id;
}
bool Project::edit_version(FilmVersion value) {
    auto it=std::ranges::find(versions_,value.id,&FilmVersion::id);
    if(it==versions_.end())return false;
    if(value.owner!=it->owner || value.image!=it->image || !assignable_stage(value.stage) ||
       !single_line(value.name) || !single_line(value.person))
        throw std::invalid_argument("versions.invalid");
    auto old=it->stage;
    if(old!=value.stage) {
        // Reclassification joins the destination without displacing a
        // deliberate choice of primary. Promotion is a separate operation.
        value.primary=!main_version(value.owner,value.stage);
    } else if(it->primary)value.primary=true;
    if(value==*it)return false;
    if(value.primary)
        for(auto& other:versions_)
            if(other.owner==value.owner && other.stage==value.stage)other.primary=false;
    if(old!=value.stage)
        for(auto& [_,display]:displays_)if(display.version==value.id) {
            display.stage=value.stage;
            ++display_epoch_;
        }
    *it=std::move(value);
    if(old!=it->stage)repair_primary(it->owner,old);
    versions_changed();
    return true;
}
bool Project::unbind_film(std::string_view id) {
    auto it=std::ranges::find(versions_,id,&FilmVersion::id);
    if(it==versions_.end())return false;
    const auto owner=it->owner;
    const auto stage=it->stage;
    if(std::erase_if(displays_,[&](const auto& item){return item.second.version==id;}))++display_epoch_;
    versions_.erase(it);
    repair_primary(owner,stage);
    // A reference may still be visible in an open view or registered on
    // another light table. Only reachable pins are written with the cut.
    versions_changed();
    return true;
}

std::pair<std::size_t,std::size_t> Project::film_interval(std::size_t track,std::size_t frame,DrawingId owner) const {
    constexpr auto bank=ScoreBank::Derived;
    const auto& cells=layers(sheet_->data(),bank).at(track).cells;
    auto first=frame,last=frame;
    // A repeat of the same number on adjacent keyed cells remains one
    // interval. Never jump over a blank or an intervening film.
    while(first) {
        if(!(cells[first].marker&9)){--first;continue;}
        if(resolve(bank,track,first-1)!=owner)break;
        --first;
    }
    while(last+1<cells.size()) {
        if((cells[last+1].marker&9) && resolve(bank,track,last+1)!=owner)break;
        ++last;
    }
    return {first,last};
}
void Project::check_displays() const {
    if(displays_.empty())return;
    const auto revision=sheet_?sheet_->content_revision():0;
    if(revision==display_sheet_ && display_mappings_==mapping_generation_)return;
    // A sheet edit can invalidate or split a hold. Keep only the same
    // authored start and identity, recomputing its end from live timing.
    std::erase_if(displays_,[&](auto& pair) {
        const auto& row=pair.second;
        return !sheet_ || row.track>=sheet_->data().derived_layers.size() ||
               row.first>=sheet_->data().derived_layers[row.track].cells.size() ||
               resolve(ScoreBank::Derived,row.track,row.first)!=row.owner ||
               film_interval(row.track,row.first,row.owner).first!=row.first;
    });
    for(auto& [_,row]:displays_)row.last=film_interval(row.track,row.first,row.owner).second;
    display_sheet_=revision;
    display_mappings_=mapping_generation_;
    ++display_epoch_;
}
const FilmDisplay* Project::display_at(ScoreBank bank,std::size_t track,std::size_t frame) const {
    if(bank!=ScoreBank::Derived || displays_.empty())return nullptr;
    check_displays();
    auto it=displays_.upper_bound({track,frame});
    if(it==displays_.begin())return nullptr;
    const auto& row=std::prev(it)->second;
    return row.track==track && frame<=row.last?&row:nullptr;
}
std::optional<DrawingId> Project::displayed(ScoreBank bank,std::size_t track,std::size_t frame)const {
    if(sheet_ && track>=sheet_->data().derived_layers.size()) {
        auto i=track-sheet_->data().derived_layers.size();
        if(i<drafts_.size())if(auto id=drafts_[i].at(frame))return id;
        return {};
    }
    if(auto* row=display_at(bank,track,frame))return row->image;
    return resolve(bank,track,frame);
}
bool Project::display_as(std::size_t track,std::size_t frame,FilmStage stage,DrawingId image,std::string version) {
    constexpr auto bank=ScoreBank::Derived;
    if(!sheet_ || !assignable_stage(stage))return false;
    const auto owner=resolve(bank,track,frame);
    if(!owner)return false;
    check_displays();
    auto [first,last]=film_interval(track,frame,*owner);
    FilmPosition position{track,first};
    if(!image || image==*owner) {
        if(!displays_.erase(position))return false;
    } else {
        const auto& d=drawing(image);
        if(!version.empty()) {
            const auto* binding=film_version(version);
            if(!binding || binding->image!=image || binding->stage!=stage)return false;
            if(binding->owner!=*owner && binding->owner!=resolve(ScoreBank::Primary,track,frame) &&
               !(production_ && original_at(track,frame).id==binding->owner))return false;
        } else if(d.pinned)return false;
        FilmDisplay next{track,first,last,*owner,image,stage,std::move(version)};
        auto it=displays_.find(position);
        if(it!=displays_.end() && it->second==next)return false;
        displays_.insert_or_assign(position,std::move(next));
        display_sheet_=sheet_->content_revision();
        display_mappings_=mapping_generation_;
    }
    ++display_epoch_;
    return true;
}
bool Project::clear_displays() {
    if(displays_.empty())return false;
    displays_.clear();
    ++display_epoch_;
    return true;
}
bool Project::seek_display(ScoreBank bank,std::size_t track,std::size_t frame) {
    auto* shown=display_at(bank,track,frame);
    if(!shown)return seek(bank,track,frame);
    activate(shown->image);
    sheet_->set_cursor(int(frame),int(track));
    return true;
}
} // namespace retas::studio
