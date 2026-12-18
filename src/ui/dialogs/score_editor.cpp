#include "score_editor.hpp"
#include "../preference_settings.hpp"
#include <QScrollBar>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include "retas/legacy_text.hpp"
#include <QAbstractTableModel>
#include <QApplication>
#include <QComboBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QPointer>
#include <QMouseEvent>
#include <QPainter>
#include <QKeyEvent>
#include <cmath>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QValidator>
#include <QVBoxLayout>

namespace paintman {
namespace {
class LabelValidator final : public QValidator {
public:
    using QValidator::QValidator;
    State validate(QString& value,int&) const override {try{return retas::encode_cp936(value.toStdString()).size()<=8?Acceptable:Invalid;}catch(...){return Invalid;}}
};
class ScoreDelegate final : public QStyledItemDelegate {
    ScoreEditor& owner_;
public:
    explicit ScoreDelegate(ScoreEditor& owner,QObject* parent):QStyledItemDelegate(parent),owner_(owner){}
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem& options,const QModelIndex& index) const override {
        auto* widget=QStyledItemDelegate::createEditor(parent,options,index);if(auto* line=qobject_cast<QLineEdit*>(widget)){line->setObjectName("score-cell-input");line->setValidator(new LabelValidator(line));QObject::connect(line,&QLineEdit::textChanged,&owner_,[this]{if(owner_.changed)owner_.changed();});}return widget;
    }
};
constexpr std::uint32_t pen_colors[]{0,0xff,0xff00,0xff0000,0xffff,0xff00ff,0xffff00};
class ExposureView final : public QTableView {
    ScoreEditor& owner_;
    std::vector<retas::ScorePencilPoint> points_;
    std::uint64_t generation_{};
    int width_{},color_index_{};
    bool rectangle_{};
    retas::ScorePencilPoint point(QPointF client)const{
        const auto native=[](const QHeaderView* header,double viewport,int units){
            const int cell=header->logicalIndexAt(int(std::floor(viewport)));
            if(cell>=0)return qRound(cell*units+(viewport-header->sectionViewportPosition(cell))*units/header->sectionSize(cell));
            const int end=viewport<0?0:header->count()-1;
            return end<0?0:qRound(end*units+(viewport-header->sectionViewportPosition(end))*units/header->sectionSize(end));
        };
        return {native(horizontalHeader(),client.x(),32),native(verticalHeader(),client.y(),14)};
    }
    void append(QPointF p){
        const auto next=point(p);
        if(points_.empty()||points_.back()!=next){
            if(points_.size()>=retas::score_objects_max_points)throw std::length_error("摄影表笔迹过长");
            points_.push_back(next);
        }
    }
    void cancel(){points_.clear();viewport()->update();}
    QPointF viewport_point(retas::ScorePencilPoint p)const{
        const auto axis=[](const QHeaderView* header,int n,int units){
            const int cell=std::clamp(n/units,0,std::max(0,header->count()-1));
            return header->sectionViewportPosition(cell)+(double(n)-double(cell)*units)*header->sectionSize(cell)/units;
        };
        return {axis(horizontalHeader(),p.x,32),axis(verticalHeader(),p.y,14)};
    }
    void draw(QPainter& p,const std::vector<retas::ScorePencilPoint>& points,int width,std::uint32_t color){
        QPen pen(QColor(color&255,(color>>8)&255,(color>>16)&255));pen.setWidthF(std::clamp(double(width)*horizontalHeader()->defaultSectionSize()/32,0.,1024.));
        p.setPen(pen);QPolygonF path;path.reserve(points.size());
        for(auto pt:points)path<<viewport_point(pt);p.drawPolyline(path);
    }
protected:
    void paintEvent(QPaintEvent* event)override{
        QTableView::paintEvent(event);
        QPainter painter(viewport());

        try{
            for(const auto& stroke:owner_.document()->typed_objects().pencils)
                if(stroke.mode==mode)draw(painter,stroke.points,stroke.stroke_width,stroke.color);
        }catch(const std::exception&){/* Other score content remains editable with opaque FF07. */}
        if(points_.empty())return;
        if(tool==1)draw(painter,points_,width_,pen_colors[color_index_]);
        else if(tool==2){
            const auto first=points_.front(),last=points_.back();
            painter.setBrush(Qt::NoBrush);painter.setPen(QPen(Qt::gray,0,Qt::DashLine));
            if(rectangle_)painter.drawRect(QRectF(viewport_point(first),viewport_point(last)).normalized());
            else painter.drawRect(QRectF(viewport_point({last.x-width_/2,last.y-width_/2}),viewport_point({last.x-width_/2+width_,last.y-width_/2+width_})));
        }
    }
    void mousePressEvent(QMouseEvent* event)override{
        if(!tool||event->button()!=Qt::LeftButton){QTableView::mousePressEvent(event);return;}
        if(!indexAt(event->position().toPoint()).isValid())return;
        try{
            PreferenceSettings saved;
            width_=tool==1?std::clamp(saved.value("Data/ScorePenTool/PenWidth",2).toInt(),0,10):
                           std::clamp(saved.value("Data/ScoreEraserToolDlg/EraserWidth",10).toInt(),0,20);
            color_index_=std::clamp(saved.value("Data/ScorePenTool/ColorIndex",0).toInt(),0,6);
            rectangle_=tool==2&&event->modifiers().testFlag(Qt::ShiftModifier);
            generation_=owner_.document()->state_generation();
            points_.clear();append(event->position());viewport()->update();
        }catch(const std::exception& e){cancel();if(owner_.error)owner_.error(QString::fromUtf8(e.what()));}
    }
    void mouseMoveEvent(QMouseEvent* event)override{
        if(points_.empty()){QTableView::mouseMoveEvent(event);return;}
        try{append(event->position());viewport()->update();}
        catch(const std::exception& e){cancel();if(owner_.error)owner_.error(QString::fromUtf8(e.what()));}
    }
    void mouseReleaseEvent(QMouseEvent* event)override{
        if(points_.empty()||event->button()!=Qt::LeftButton){QTableView::mouseReleaseEvent(event);return;}
        const QPointer<ExposureView> alive(this);
        const QPointer<ScoreEditor> editor(&owner_);
        const auto report=owner_.error;
        try{
            append(event->position());auto samples=std::move(points_);cancel();
            const auto d=owner_.document();if(generation_!=d->state_generation()||samples.size()<2)return;
            bool changed{};
            if(tool==1){
                retas::ScorePencilObject stroke;stroke.stroke_width=width_;stroke.color=pen_colors[color_index_];
                stroke.mode=mode;stroke.points=std::move(samples);changed=d->add_pencil(std::move(stroke));
            }else if(!rectangle_)changed=d->erase_pencil(mode,samples,width_,width_);
            else{
                const auto a=samples.front(),b=samples.back();
                if(a.x==b.x||a.y==b.y)return;
                const int w=std::abs(a.x-b.x)+2,h=std::abs(a.y-b.y)+2;
                const retas::ScorePencilPoint center{std::min(a.x,b.x)-1+w/2,std::min(a.y,b.y)-1+h/2};
                changed=d->erase_pencil(mode,std::span(&center,1),w,h);
            }
            const auto notify=owner_.changed;
            if(changed&&notify)notify();
        }catch(const std::exception& e){if(alive)cancel();if(editor&&report)report(QString::fromUtf8(e.what()));}
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(!points_.empty()&&e->key()==Qt::Key_Escape){cancel();return;}
        QTableView::keyPressEvent(e);
    }
    bool viewportEvent(QEvent* e)override{
        if(!points_.empty()&&(e->type()==QEvent::UngrabMouse||e->type()==QEvent::Hide))cancel();
        return QTableView::viewportEvent(e);
    }
public:
    int tool{};
    std::uint16_t mode{1};
    explicit ExposureView(ScoreEditor& owner):QTableView(&owner),owner_(owner){}
    void tool_changed(int value){cancel();tool=value;}
    bool submit_editor(const std::function<bool()>& valid){
        const QPointer<ExposureView> alive(this);
        for(auto* line:findChildren<QLineEdit*>("score-cell-input"))if(line->isVisible()){
            const QPointer<QLineEdit> editor(line);commitData(line);if(!alive||!valid())return false;if(editor)closeEditor(editor,QAbstractItemDelegate::NoHint);return true;
        }
        return valid();
    }
};
}
class ScoreTableModel final : public QAbstractTableModel {
    ScoreEditor& editor_;
public:
    retas::ScoreBank bank{retas::ScoreBank::Primary};
    bool valid_edit{true};
    explicit ScoreTableModel(ScoreEditor& editor):QAbstractTableModel(&editor),editor_(editor){}
    const auto& layers() const {const auto& d=editor_.document()->data();return bank==retas::ScoreBank::Primary?d.primary_layers:d.derived_layers;}
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:editor_.document()->data().general.frame_count;}
    int columnCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:editor_.document()->data().general.layer_count;}
    QVariant headerData(int section,Qt::Orientation orientation,int role) const override {
        if(role!=Qt::DisplayRole)return {};
        if(orientation==Qt::Vertical)return section+1;
        if(section<0||section>=int(layers().size()))return {};
        return QString::fromStdString(retas::decode_cp936(layers()[section].name));
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if(!index.isValid()||index.row()<0||index.row()>=rowCount()||index.column()<0||index.column()>=columnCount())return {};
        const auto& cell=layers()[index.column()].cells[index.row()];
        if(role==Qt::DisplayRole||role==Qt::EditRole){
            if(cell.marker&1){const auto end=std::find(cell.label.begin(),cell.label.end(),0);return QString::fromStdString(retas::decode_cp936(std::span(cell.label.begin(),end)));}
            if(role==Qt::EditRole)return QString();
            if(cell.marker&2)return QString("+");if(cell.marker&4)return QString("−");if(cell.marker&8)return QString("×");
        }
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {return index.isValid()?Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsEditable:Qt::NoItemFlags;}
    bool setData(const QModelIndex& index,const QVariant& value,int role) override {
        if(role!=Qt::EditRole||!index.isValid()||index.row()<0||index.row()>=rowCount()||index.column()<0||index.column()>=columnCount())return false;
        const QPointer<ScoreEditor> alive(&editor_);const auto document=editor_.document();
        try{
            const auto text=value.toString();const auto bytes=retas::encode_cp936(text.toStdString());
            const bool modified=bytes.empty()?document->clear_exposure(bank,index.column(),index.row(),1):document->set_exposure(bank,index.column(),index.row(),1,bytes);
            valid_edit=true;if(modified){emit dataChanged(index,index);if(alive&&alive->changed)alive->changed();}return true;
        }catch(const std::exception& e){if(alive){valid_edit=false;if(alive->error)alive->error(QString::fromUtf8(e.what()));}return false;}
    }
    void refresh(){beginResetModel();endResetModel();}
};
ScoreEditor::ScoreEditor(std::shared_ptr<retas::ScoreDocument> document,QWidget* parent):QWidget(parent),document_(std::move(document)){
    setObjectName("score-editor");auto* layout=new QVBoxLayout(this);
    bank_=new QComboBox(this);bank_->setObjectName("score-bank");bank_->addItems({"原画","动画"});auto* tools=new QHBoxLayout;
    tools->addWidget(bank_,1);
    auto* fill=new QPushButton("自动填写…",this);
    fill->setObjectName("score-auto-input");
    tools->addWidget(fill);
    auto* drawing=new QComboBox(this);drawing->setObjectName("score-mark-tool");
    drawing->addItems({"曝光编号","手绘笔","橡皮"});tools->addWidget(drawing);
    auto* settings=new QPushButton("笔触设置…",this);settings->setEnabled(false);tools->addWidget(settings);
    connect(drawing,&QComboBox::currentIndexChanged,this,[this,settings](int value){
        static_cast<ExposureView*>(table_)->tool_changed(value);
        settings->setEnabled(value!=0);
    });
    connect(settings,&QPushButton::clicked,this,[this,drawing]{
        const bool pen=drawing->currentIndex()==1;
        const QString prefix=pen?"Data/ScorePenTool/":"Data/ScoreEraserToolDlg/";
        const QString width_key=prefix+(pen?"PenWidth":"EraserWidth");
        const QPointer<ScoreEditor> alive(this);
        try{
            PreferenceSettings saved;
            QPointer<QDialog> dialog=new QDialog(this);
            const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});
            dialog->setWindowTitle(pen?"摄影表手绘笔":"摄影表橡皮");
            auto* form=new QFormLayout(dialog);
            auto* width=new QSpinBox(dialog);width->setRange(0,pen?10:20);
            width->setValue(saved.value(width_key,pen?2:10).toInt());form->addRow("宽度",width);
            auto* colors=new QComboBox(dialog);
            if(pen){colors->addItems({"黑","红","绿","蓝","黄","品红","青"});
                colors->setCurrentIndex(std::clamp(saved.value(prefix+"ColorIndex",0).toInt(),0,6));form->addRow("颜色",colors);}
            else colors->hide();
            auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
            connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
            connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
            if(dialog->exec()!=QDialog::Accepted||!dialog)return;
            saved.setValue(width_key,width->value());if(pen)saved.setValue(prefix+"ColorIndex",colors->currentIndex());
            flush_native_preferences();
        }catch(const std::exception& e){if(alive&&error)error(QString::fromUtf8(e.what()));}
    });
    layout->addLayout(tools);
    connect(fill,&QPushButton::clicked,this,[this]{
        const QPointer<ScoreEditor> alive(this);
        try{auto_input();}catch(const std::exception& e){if(alive&&error)error(QString::fromUtf8(e.what()));}
    });
    table_=new ExposureView(*this);table_->setObjectName("score-exposures");model_=new ScoreTableModel(*this);table_->setModel(model_);table_->setSelectionMode(QAbstractItemView::ContiguousSelection);table_->setItemDelegate(new ScoreDelegate(*this,table_));table_->horizontalHeader()->setDefaultSectionSize(72);table_->verticalHeader()->setDefaultSectionSize(24);layout->addWidget(table_);
    connect(table_->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex& index){if(!index.isValid())return;try{document_->set_cursor(index.row(),index.column());}catch(const std::exception&){const QSignalBlocker blocked(table_->selectionModel());const auto& cursor=document_->data().general;table_->setCurrentIndex(model_->index(cursor.current_frame,cursor.current_layer));}});
    connect(bank_,&QComboBox::currentIndexChanged,this,[this](int index){const QPointer<ScoreEditor> alive(this);const auto finished=finish_edit();if(!alive)return;if(!finished){QSignalBlocker guard(bank_);bank_->setCurrentIndex(model_->bank==retas::ScoreBank::Primary?0:1);return;}const auto previous=table_->horizontalScrollBar()->value();const auto vertical=table_->verticalScrollBar()->value();horizontal_positions_[model_->bank==retas::ScoreBank::Primary?0:1]=previous;model_->bank=index?retas::ScoreBank::Derived:retas::ScoreBank::Primary;
        auto* exposure=static_cast<ExposureView*>(table_);exposure->tool_changed(exposure->tool);exposure->mode=index?2:1;
        model_->refresh();if(!alive)return;table_->horizontalScrollBar()->setValue(PreferenceSettings().value("PrefInfo/CScoreScrollEachLayer",1).toInt()?horizontal_positions_[index?1:0]:previous);table_->verticalScrollBar()->setValue(vertical);});
}
void ScoreEditor::auto_input(){
    const QPointer<ScoreEditor> alive(this);
    if(!finish_edit()||!alive)return;
    const auto selection=table_->selectionModel()->selection();
    if(selection.size()!=1)throw std::invalid_argument("请选择连续的摄影表单元格。");
    const auto range=selection.first();
    const auto generation=document_->state_generation();
    const auto bank=model_->bank;
    const QString prefix="Data/ScoreAutoInputDlg/";
    const std::array<QString,4> keys{"ScoreInputStart","ScoreInputEnd","ScoreInputCount","ScoreInputRepeat"};
    const std::array<QString,4> labels{"起始编号","结束编号","每张占帧数","循环次数（0 为填满选区）"};
    PreferenceSettings saved;
    std::array<QVariant,4> values;
    std::array<QSpinBox*,4> fields;
    QPointer<QDialog> dialog=new QDialog(this);
    const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setWindowTitle("自动填写曝光编号");
    dialog->setObjectName("score-auto-input-dialog");
    auto* form=new QFormLayout(dialog);
    for(std::size_t i=0;i<keys.size();++i){
        values[i]=saved.value(prefix+keys[i],1);
        fields[i]=new QSpinBox(dialog);
        fields[i]->setObjectName(keys[i]);
        fields[i]->setRange(i==3?0:1,6000);
        fields[i]->setValue(int(std::clamp<qint64>(values[i].toLongLong(),fields[i]->minimum(),6000)));
        form->addRow(labels[i],fields[i]);
    }
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    const auto accepted=dialog->exec()==QDialog::Accepted;
    if(!alive||!dialog)return;
    for(std::size_t i=0;i<keys.size();++i){
        if(accepted)values[i]=fields[i]->value();
        saved.setValue(prefix+keys[i],values[i]);
    }
    flush_native_preferences();
    if(!accepted||generation!=document_->state_generation()||model_->bank!=bank||
       table_->selectionModel()->selection()!=selection)return;
    document_->auto_input(bank,range.left(),range.right(),range.top(),range.bottom(),
                          values[0].toInt(),values[1].toInt(),values[2].toInt(),values[3].toInt());
    emit model_->dataChanged(range.topLeft(),range.bottomRight());
    if(alive&&changed)changed();
}
bool ScoreEditor::finish_edit(){
    const QPointer<ScoreEditor> alive(this);model_->valid_edit=true;
    if(auto* line=table_->findChild<QLineEdit*>("score-cell-input");line&&line->isVisible()&&!line->hasAcceptableInput()){if(error)error("曝光编号需要不超过八个原版编码字节。");return false;}
    return static_cast<ExposureView*>(table_)->submit_editor([alive]{return alive&&alive->model_->valid_edit;});
}
void ScoreEditor::refresh(){if(auto* line=table_->findChild<QLineEdit*>("score-cell-input");line&&line->isVisible())return;const QPointer<ScoreEditor> alive(this);const auto general=document_->data().general;model_->refresh();if(!alive)return;table_->setCurrentIndex(model_->index(general.current_frame,general.current_layer));}
bool ScoreEditor::has_pending_edit() const {for(auto* line:table_->findChildren<QLineEdit*>("score-cell-input"))if(line->isVisible()&&line->text()!=model_->data(table_->currentIndex(),Qt::EditRole).toString())return true;return false;}
}
