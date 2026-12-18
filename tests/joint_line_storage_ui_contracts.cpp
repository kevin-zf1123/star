#include "main_window.hpp"
#include "options/joint_line_options.hpp"
#include "platform_paths.hpp"
#include "retas/joint_line.hpp"
#include "retas/vector_face_archive.hpp"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace retas;
namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
// Independent primitive CEL literals shared in shape with the core cut-only
// oracle. The expected archive is authored without calling the edit kernel.
template<class T>T& get(std::vector<VectorPoolRecord<T>>& pool,int id){const auto i=std::ranges::find(pool,id,&VectorPoolRecord<T>::index);if(i==pool.end())throw std::runtime_error("dead test identity");return i->value;}
VectorPaintArchive rods(std::vector<std::pair<VectorFaceVertex,VectorFaceVertex>> points){VectorPaintArchive a;a.base.high_water.fill(-1);a.face_high_water.fill(-1);a.border.common.resolution=2304;VectorArchiveRegion exterior;exterior.outer.region=0;
    for(std::size_t i=0;i<points.size();++i){const int id=int(i),v=id*2;const auto [p,q]=points[i];for(auto [index,xy]:{std::pair{v,p},std::pair{v+1,q}}){a.base.vertices.push_back({index,{xy.x,xy.y,{id}},{}});a.border.vertices.push_back(index);}const int x=(p.x+q.x)/2,y=(p.y+q.y)/2;a.base.subcurves.push_back({id,{v,v+1,x,y,id,{}},{}});VectorModelCurve m;m.flags=3;m.line=-1;m.targets={id,id};m.target_kinds={0,0};m.crosspoints={-1,-1};m.subcurves={id};const VectorBounds box{std::min(p.x,q.x),std::min(p.y,q.y),std::max(p.x,q.x)+1,std::max(p.y,q.y)+1};m.scalars={box.left,box.top,box.right,box.bottom,0,0,0,0};a.base.models.push_back({id,m,{}});a.border.models.push_back(id);a.loops.push_back({id,{{{id,1},{id,0}},0,box,{}},{}});exterior.holes.push_back(id);}
    a.regions.push_back({0,exterior,{}});a.border.regions={0};a.base.high_water={int(points.size()*2)-1,-1,int(points.size())-1,int(points.size())-1,-1,-1};a.face_high_water={int(points.size())-1,0,-1,-1,-1,-1};return a;
}
Layer layer(const VectorPaintArchive& a,unsigned bits=32){Layer l;l.family=0x21200000;l.common.resolution=144;l.common.depth=int(bits);Plane p;p.family=bits==32?0x22100001:0x22100002;p.common.resolution=2304;p.common.depth=0;Writer w;w.i32(0);w.i32(0);w.i32(0);p.specific=w.data;l.planes={p};l.specific=encode_vector_paint_archive(a);return l;}
VectorPaintArchive input_literal(){auto a=rods({{{0,0},{-32,0}},{{0,0},{0,32}},{{-32,16},{-30,18}}});a.border.common.depth=0;get(a.base.subcurves,1).vertex_a=0;get(a.base.vertices,0).subcurves={0,1};std::erase_if(a.base.vertices,[](const auto& v){return v.index==2;});std::erase(a.border.vertices,2);get(a.base.subcurves,2).control_x=32;get(a.base.subcurves,2).control_y=-16;auto& target=get(a.base.models,2);target.flags=2;target.line=0;target.scalars={-32,-16,33,19,-48,-32,49,35};get(a.loops,2).archived_bounds={-32,-16,33,19};VectorLine line;line.members={{2,1}};line.half_width_bits=0x41800000;line.color=0x0000123456789abcull;line.archived_bounds={-48,-32,49,35};a.base.lines={{0,line,{}}};a.base.high_water[5]=0;return a;}
VectorPaintArchive output_literal(){auto a=input_literal();get(a.base.vertices,4).subcurves={3};get(a.base.vertices,5).subcurves={4};a.base.vertices.insert(a.base.vertices.begin()+2,{2,{0,0,{3,4}},{}});a.border.vertices.push_back(2);a.base.subcurves.pop_back();a.base.subcurves.push_back({3,{4,2,0,0,3,{}},{}});a.base.subcurves.push_back({4,{2,5,1,1,4,{}},{}});auto old=a.base.models.back().value;a.base.models.pop_back();old.subcurves={3};old.scalars={-32,0,1,17,-48,-16,17,33};a.base.models.push_back({3,old,{}});old.subcurves={4};old.scalars={-30,0,2,19,-46,-16,18,35};a.base.models.push_back({4,old,{}});a.border.models={0,1,3,4};get(a.loops,2).members={{3,1},{4,1},{4,0},{3,0}};get(a.base.lines,0).members={{3,1},{4,1}};a.base.high_water={5,-1,4,4,-1,0};return a;}
Layer owner_literal(const VectorPaintArchive& a,int bits){auto l=layer(a,unsigned(bits));l.common.width=l.common.height=8;l.common.flags[2]=1;Plane p;p.family=bits==32?0x21110001:0x21120001;p.common.resolution=2304;p.common.depth=0;p.common.flags[2]=1;Writer w;w.i32(1);w.i32(0);p.specific=w.data;l.planes.insert(l.planes.begin(),p);return l;}

DocumentData document_literal(int bits,bool output=false){auto d=make_document(8,8,bits);d.layers[0]=owner_literal(output?output_literal():input_literal(),bits);return d;}

QAction* action(paintman::MainWindow& window,const char* id){
    auto* result=window.findChild<QAction*>(id);check(result,"public command exists");return result;
}
void command(paintman::MainWindow& window,const char* id){
    auto* result=action(window,id);check(result->isEnabled(),"public command is enabled");result->trigger();
}
void storage_only(const QString& path,int bits,int x,int y){
    auto input=document_literal(bits),expected=document_literal(bits,true);
    input.layers[0].common.x=expected.layers[0].common.x=x;
    input.layers[0].common.y=expected.layers[0].common.y=y;
    const auto input_bytes=encode_cel(input),expected_bytes=encode_cel(expected);
    write_file_atomic(paintman::native_path(path),input_bytes);
    paintman::MainWindow window;window.open_file(path);
    auto* canvas=window.active_canvas();check(canvas,"CEL opens through production file route");
    const auto owner=canvas->document;owner->data=input;
    owner->set_region_selection(rectangle_selection({x,y,1,1}));
    auto* options=dynamic_cast<paintman::JointLineOptions*>(window.findChild<QWidget*>("joint-line-options"));
    check(options,"production JointLine provider exists");
    auto settings=options->settings();settings.gap_px=1;settings.gather_vector_edge=0;options->set_settings(settings);options->changed();
    auto* units=options->findChild<QComboBox*>("joint-line-units");check(units,"unit provider exists");units->setCurrentIndex(1);units->setCurrentIndex(0);
    owner->transact("redo sentinel",[](auto& data){data.layers[0].common.x+=1;});owner->undo();
    const auto selection=owner->region_selection;const auto generation=owner->state_generation();canvas->refresh();
    command(window,"WINDOW_NEWCELWINDOW");auto* peer=window.active_canvas();
    check(peer&&peer!=canvas&&peer->document==owner,"second view shares the production document");
    auto kernel=input;const auto result=apply_joint_line(kernel,settings,false,Rect{0,0,1,1},{},{},{},LineEditCaller::Menu);
    check(result.handled&&!result.performed&&result.storage_changed&&result.dirty.width>0&&result.dirty.height>0,
        "fixture changes topology and positive converter damage without native BOOL");
    check(encode_cel(kernel)==expected_bytes,"kernel matches the independent complete CEL oracle");
    command(window,"EDIT_JOINTLINE");
    check(encode_cel(owner->data)==expected_bytes,"menu publishes the complete cut-only CEL including topology and allocator H");
    check(owner->state_generation()==generation+1&&owner->modified()&&owner->can_undo()&&!owner->can_redo(),
        "storage-only menu publishes exactly one content generation and history item");
    check(owner->region_selection==selection&&canvas->display_cache()==peer->display_cache(),
        "publication retains selection and refreshes shared views");
    const auto saved=path+".saved.cel";write_file_atomic(paintman::native_path(saved),encode_cel(owner->data));
    check(encode_cel(decode_cel(read_file(paintman::native_path(saved))))==expected_bytes,"saved CEL reopens with exact cut topology");
    command(window,"EDIT_UNDO");
    check(encode_cel(owner->data)==input_bytes&&!owner->modified()&&!owner->can_undo()&&owner->can_redo()&&owner->region_selection==selection,
        "one menu Undo restores source, clean state and live selection");
    settings.gap_px=0;options->set_settings(settings);options->changed();const auto no_op_generation=owner->state_generation();
    command(window,"EDIT_JOINTLINE");
    check(owner->state_generation()==no_op_generation&&!owner->can_undo()&&owner->can_redo()&&encode_cel(owner->data)==input_bytes,
        "zero-gap menu preserves source, generation and old Redo");
    command(window,"EDIT_REDO");
    check(encode_cel(owner->data)==expected_bytes&&owner->modified()&&!owner->can_redo()&&owner->region_selection==selection,
        "one menu Redo restores exact cut-only result");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    app.setOrganizationName("PaintManContractTests");app.setApplicationName("JointLineStorageUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temporary;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temporary.path());
    try{check(temporary.isValid(),"temporary directory exists");for(int bits:{32,64})for(auto origin:{std::array{0,0},std::array{3,2}})
        storage_only(temporary.filePath(QString("cut-%1-%2.cel").arg(bits).arg(origin[0])),bits,origin[0],origin[1]);
        std::cout<<checks<<" JointLine storage command checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
