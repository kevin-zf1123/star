#include "batch_palette.hpp"
#include "retas/layer_plane.hpp"
#include "../preference_settings.hpp"
#include "../dialogs/preference_file_dialog.hpp"
#include <QComboBox>
#include <QApplication>
#include <QHeaderView>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QTableWidget>
#include <QSpinBox>
#include <cmath>
#include <QCheckBox>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSplitter>
#include <QStandardPaths>
#include <QVBoxLayout>
namespace paintman {
namespace {
constexpr int add_kinds[]{10,9,15,8,7,16,11,4,3,5,6,17,18,21,22,23,24,25,26,27,28,29,30,31,19,32,34,35};
QString label(int kind){
    if(kind==1)return "输入";if(kind==2)return "输出";if(kind==23)return "连续填充";
    return QString::fromUtf8(retas::batch_operation_name(kind));
}
std::string raw(const QString& value){
    const auto encoded=retas::encode_native_preference_text(value.toStdString(),native_preferences_encoding());
    return {encoded.begin(),encoded.end()};
}
QString display(const std::string& value){
    return QString::fromStdString(retas::decode_native_preference_text(std::span(reinterpret_cast<const std::uint8_t*>(value.data()),value.size()),native_preferences_encoding()));
}
retas::BatchItemSlot operation(int kind){
    retas::BatchItemSlot item;item.kind=kind;
    if(kind==23)item.value=retas::ConsecutiveFillItem{};else item.value=retas::default_batch_operation(kind);
    return item;
}
retas::BatchListSlot recipe(const std::string& name,int kind,const retas::NativeBatchSetDefaults& defaults,int middle=0){
    retas::BatchList list;list.name=name;list.focus=0;
    retas::BatchItemSlot input;input.kind=1;input.value=retas::BatchInputItem{};list.items.push_back(std::move(input));
    if(middle)list.items.push_back(operation(middle));
    retas::BatchOutputItem output;output.path=defaults.output_path;output.layer_name=defaults.layer_name;
    output.number_kind=defaults.number_kind;output.number=defaults.number;output.extension="cel";output.cut_folder_name="";
    output.warn=int(kind==1||kind==2||kind==3||kind==5);
    retas::BatchItemSlot last;last.kind=2;last.value=std::move(output);list.items.push_back(std::move(last));
    return {kind,std::move(list)};
}
}
BatchPalette::BatchPalette(QWidget* parent):QWidget(parent){
    auto* layout=new QVBoxLayout(this);
    splitter_=new QSplitter(Qt::Vertical,this);splitter_->setObjectName("batch-list-divider");
    lists_=new QListWidget(splitter_);lists_->setObjectName("batch-recipes");
    steps_=new QListWidget(splitter_);steps_->setObjectName("batch-steps");layout->addWidget(splitter_,1);
    fill_rows_=new QTableWidget(this);fill_rows_->setObjectName("batch-fill-rows");fill_rows_->setColumnCount(4);fill_rows_->setHorizontalHeaderLabels({"X","Y","RGBA16","启用"});fill_rows_->setSelectionBehavior(QAbstractItemView::SelectRows);fill_rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);fill_rows_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);layout->addWidget(fill_rows_);fill_rows_->hide();
    connect(fill_rows_,&QTableWidget::currentCellChanged,this,[this](int row,int,int,int){if(auto* fill=current_fill();fill&&row>=0&&row<int(fill->rows.size()))fill->current_row=row;});
    auto* row=new QHBoxLayout;layout->addLayout(row);status_=new QLabel(this);status_->setWordWrap(true);layout->addWidget(status_);
    const auto button=[&](const char* text,auto action){
        auto* b=new QPushButton(text,this);row->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,action]{const QPointer<BatchPalette> alive(this);
            try{load();action();}catch(const std::exception& e){if(alive)status_->setText(QString::fromUtf8(e.what()));}});
    };
    button("新建集合…",[this]{new_list();});button("添加步骤…",[this]{add_step();});
    row=new QHBoxLayout;layout->addLayout(row);
    button("步骤设置…",[this]{edit_step();});button("应用到画稿",[this]{run();});button("处理文件",[this]{run_files();});
    connect(lists_,&QListWidget::currentRowChanged,this,[this]{show_steps();});
    connect(steps_,&QListWidget::currentRowChanged,this,[this](int i){
        int row=lists_->currentRow();if(i<0||row<0||row>=int(set_.lists.size())||!set_.lists[row].list)return;
        if(set_.lists[row].list->focus!=i){set_.lists[row].list->focus=i;dirty_=true;}
        show_fill_rows();
    });
}
void BatchPalette::showEvent(QShowEvent* e){
    QWidget::showEvent(e);
    try{load();}catch(const std::exception& ex){status_->setText(QString::fromUtf8(ex.what()));}
}
void BatchPalette::load(){
    if(loaded_)return;
    PreferenceSettings saved;
    const auto documents=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    defaults_.open_folder=defaults_.output_path=raw(documents);
    defaults_.layer_name=raw(saved.value("PrefInfo/NewFileName","untitled").toString());
    defaults_.number=saved.value("PrefInfo/NewFileNumber",1).toInt();defaults_.number_kind=0;
    retas::BatchSet next;
    if(const auto root=native_preferences_root())next=retas::load_native_batch_set_preferences(*root,defaults_,{},native_preferences_encoding());
    if(!next.open_folder)next.open_folder=defaults_.open_folder;
    if(next.lists.empty()){
        dirty_=true;
        const int middle[]{23,22,24,25,19};
        for(int i=0;i<5;++i)next.lists.push_back(recipe(raw(retas::batch_operation_kind(middle[i])?label(middle[i]):QString("Consecutive Fill")),i+1,defaults_,middle[i]));
    }
    QStringList names;
    for(const auto& slot:next.lists)names<<display(slot.list?slot.list->name:"");
    set_=std::move(next);next_kind_=saved.value("BatchPaletteView/BatchPalette_CurrentSet",8).toInt();
    loaded_=true;lists_->addItems(names);
    lists_->setCurrentRow(std::clamp(saved.value("BatchPaletteView/BatchPalette_CurrentSetList",0).toInt(),0,int(set_.lists.size()-1)));
    const int top=std::clamp(saved.value("BatchPaletteView/BatchPalette_Separate1",91).toInt(),91,451);
    const int offset=splitter_->mapTo(this,QPoint{}).y();
    splitter_->setSizes({std::max(1,top-offset),std::max(1,height()-top)});
}
void BatchPalette::show_steps(){
    QSignalBlocker blocked(steps_);steps_->clear();const int row=lists_->currentRow();
    if(row<0||row>=int(set_.lists.size()))return;
    if(const auto& list=set_.lists[row].list){
        for(const auto& item:list->items)steps_->addItem(label(item.kind));
        steps_->setCurrentRow(list->focus);
    }
    show_fill_rows();
}
retas::ConsecutiveFillItem* BatchPalette::current_fill(){
    const int row=lists_->currentRow(),step=steps_->currentRow();
    if(row<0||row>=int(set_.lists.size())||!set_.lists[row].list)return nullptr;
    auto& items=set_.lists[row].list->items;
    if(step<0||step>=int(items.size())||items[step].kind!=23)return nullptr;
    return std::get_if<retas::ConsecutiveFillItem>(&items[step].value);
}
void BatchPalette::show_fill_rows(){
    QSignalBlocker blocked(fill_rows_);auto* fill=current_fill();fill_rows_->setVisible(fill!=nullptr);fill_rows_->setRowCount(fill?int(fill->rows.size()):0);if(!fill)return;
    for(int r=0;r<int(fill->rows.size());++r){const auto& v=fill->rows[r];const QStringList values{QString::number(v.x),QString::number(v.y),QString::number(v.color,16),QString::number(v.done)};for(int c=0;c<4;++c)fill_rows_->setItem(r,c,new QTableWidgetItem(values[c]));}
    fill_rows_->setCurrentCell(fill->current_row,0);
}
bool BatchPalette::record_fill_point(int x,int y,std::uint64_t color){
    if(!isVisible())return false;auto* fill=current_fill();if(!fill)return false;
    retas::record_consecutive_fill_point(*fill,x,y,color);dirty_=true;show_fill_rows();return true;
}
void BatchPalette::new_list(){
    const QPointer<BatchPalette> alive(this);bool ok{};
    const auto name=QInputDialog::getText(this,"新建集合","名称",QLineEdit::Normal,{},&ok);
    if(!alive||!ok||name.isEmpty())return;
    set_.lists.push_back(recipe(raw(name),6,defaults_));dirty_=true;
    lists_->addItem(name);lists_->setCurrentRow(lists_->count()-1);save();
}
void BatchPalette::add_step(){
    const int row=lists_->currentRow();if(row<0||!set_.lists[row].list)return;
    QStringList choices;int current=0;for(int kind:add_kinds){if(kind==next_kind_)current=choices.size();choices<<label(kind);}
    const QPointer<BatchPalette> alive(this);bool ok{};
    const auto selected=QInputDialog::getItem(this,"添加批处理步骤","操作",choices,current,false,&ok);
    if(!alive||!ok||row!=lists_->currentRow())return;
    auto& list=*set_.lists[row].list;
    if(list.items.size()<2)throw std::invalid_argument("此集合缺少输入或输出步骤。");
    const int kind=add_kinds[choices.indexOf(selected)],position=std::clamp(list.focus+1,1,int(list.items.size()-1));
    list.items.insert(list.items.begin()+position,operation(kind));list.focus=position;next_kind_=kind;
    dirty_=true;show_steps();save();
}
void BatchPalette::edit_step(){
    const int row=lists_->currentRow(),step=steps_->currentRow();
    if(row<0||step<0)return;
    const QPointer<BatchPalette> alive(this);
    auto draft=edit_item(set_.lists.at(row).list->items.at(step));
    if(!draft||!alive||row!=lists_->currentRow()||step!=steps_->currentRow())return;
    set_.lists[row].list->items[step]=std::move(*draft);dirty_=true;show_fill_rows();save();
}
std::optional<retas::BatchItemSlot> BatchPalette::edit_item(retas::BatchItemSlot draft){
    const QPointer<BatchPalette> alive(this);
    QPointer<QDialog> dialog=new QDialog(this);
    const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setWindowTitle(label(draft.kind));dialog->setObjectName("batch-step-settings");
    auto* form=new QFormLayout(dialog);std::function<void()> accept;
    if(auto* input=std::get_if<retas::BatchInputItem>(&draft.value)){
        auto* mode=new QComboBox(dialog);mode->addItems({"文件列表","文件夹列表","当前胶片"});mode->setCurrentIndex(input->source_kind);
        form->addRow("输入来源",mode);
        std::array<QListWidget*,2> paths{};
        for(int i=0;i<2;++i){
            paths[i]=new QListWidget(dialog);for(const auto& text:(i?input->folders:input->files))paths[i]->addItem(display(text));
            form->addRow(i?"文件夹":"文件",paths[i]);
            auto* buttons=new QHBoxLayout;form->addRow(buttons);
            auto* add=new QPushButton("添加…",dialog);auto* remove=new QPushButton("移除",dialog);buttons->addWidget(add);buttons->addWidget(remove);
            connect(remove,&QPushButton::clicked,dialog,[list=paths[i]]{delete list->takeItem(list->currentRow());});
            connect(add,&QPushButton::clicked,dialog,[i,list=paths[i],dialog,mode]{
                QStringList chosen;
                if(i){auto path=preference_directory("BatchFolder",dialog,"选择批处理文件夹");
                    if(!path.isEmpty()){chosen<<path;PreferenceSettings().setValue("InitialFolder/BatchFolder/InitialFolderPath",QFileInfo(path).absolutePath());}}
                else chosen=preference_open_files("BatchFile",dialog,"选择批处理画稿",{},image_open_filter());
                if(dialog&&!chosen.isEmpty()){list->addItems(chosen);list->setCurrentRow(list->count()-1);mode->setCurrentIndex(i);}
            });
        }
        accept=[=]{input->source_kind=mode->currentIndex();for(int i=0;i<2;++i){
            auto& values=i?input->folders:input->files;values.clear();
            for(int j=0;j<paths[i]->count();++j)values.push_back(raw(paths[i]->item(j)->text()));
            (i?input->focus_folder:input->focus_file)=paths[i]->currentRow();
        }};
    }else if(auto* output=std::get_if<retas::BatchOutputItem>(&draft.value)){
        auto* mode=new QComboBox(dialog);mode->addItems({"按编号输出","保留文件名","保存输入文件"});mode->setCurrentIndex(output->source_kind);
        form->addRow("输出方式",mode);
        const auto text=[&](QString name,const std::optional<std::string>& value){auto* field=new QLineEdit(display(value.value_or("")),dialog);form->addRow(name,field);return field;};
        auto* path=text("目标目录",output->path);auto* stem=text("名称",output->layer_name);auto* extension=text("扩展名",output->extension);
        auto* cut=text("镜头子目录",output->cut_folder_name);
        auto* number=new QSpinBox(dialog);number->setRange(0,INT_MAX);number->setValue(output->number.value_or(1));form->addRow("起始编号",number);
        auto* browse=new QPushButton("选择目录…",dialog);form->addRow(browse);
        connect(browse,&QPushButton::clicked,dialog,[dialog,path]{const auto folder=QFileDialog::getExistingDirectory(dialog,"批处理输出",path->text());if(dialog&&!folder.isEmpty())path->setText(folder);});
        accept=[=]{output->source_kind=mode->currentIndex();output->path=raw(path->text());output->layer_name=raw(stem->text());
            output->extension=raw(extension->text());output->cut_folder_name=raw(cut->text());output->number=number->value();};
    }else if(auto* fill=std::get_if<retas::ConsecutiveFillItem>(&draft.value)){
        std::array<QCheckBox*,4> flags{};const std::array names{"执行此步骤","显示设置对话框","使用自身设置","建立调整"};const std::array values{fill->selected,fill->show_dialog,fill->own_setting,fill->make_adjust};
        for(int i=0;i<4;++i){flags[i]=new QCheckBox(names[i],dialog);flags[i]->setChecked(values[i]);flags[i]->setObjectName(QString("batch-fill-flag-%1").arg(i));form->addRow(flags[i]);}
        auto* layers=new QTableWidget(18,2,dialog);layers->setObjectName("batch-fill-layers");layers->setHorizontalHeaderLabels({"选择","检查"});
        for(int r=0;r<18;++r){layers->setVerticalHeaderItem(r,new QTableWidgetItem(QString::fromUtf8(retas::layer_family_name(retas::consecutive_fill_families[r]).data())));for(int c=0;c<2;++c){auto* item=new QTableWidgetItem;item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsUserCheckable);item->setCheckState((c?fill->layers[r].check:fill->layers[r].select)?Qt::Checked:Qt::Unchecked);layers->setItem(r,c,item);}}form->addRow(layers);
        auto* table=new QTableWidget(int(fill->rows.size()),4,dialog);table->setObjectName("batch-fill-settings-rows");table->setHorizontalHeaderLabels({"X","Y","RGBA16","启用"});form->addRow(table);
        for(int r=0;r<table->rowCount();++r){const auto& value=fill->rows[r];
            const QStringList v{QString::number(value.x),QString::number(value.y),QString::number(value.color,16),QString::number(value.done)};
            for(int c=0;c<4;++c)table->setItem(r,c,new QTableWidgetItem(v[c]));}
        accept=[=]{fill->selected=flags[0]->isChecked();fill->show_dialog=flags[1]->isChecked();fill->own_setting=flags[2]->isChecked();fill->make_adjust=flags[3]->isChecked();
            for(int r=0;r<18;++r)fill->layers[r]={layers->item(r,0)->checkState()==Qt::Checked,layers->item(r,1)->checkState()==Qt::Checked};
            for(int r=0;r<table->rowCount();++r){auto& v=fill->rows[r];bool x{},y{},color{},done{};
            v.x=table->item(r,0)->text().toInt(&x);v.y=table->item(r,1)->text().toInt(&y);
            v.color=table->item(r,2)->text().toULongLong(&color,16);v.done=table->item(r,3)->text().toInt(&done);
            if(!x||!y||!color||!done)throw std::invalid_argument("填充点包含无效数值。");
        }};
    }else if(auto* operation=std::get_if<retas::BatchOperationItem>(&draft.value)){
        auto* selected=new QCheckBox("执行此步骤",dialog);selected->setChecked(operation->common.selected);form->addRow(selected);
        auto* parameters=new QTableWidget(int(operation->parameters.size()),2,dialog);
        parameters->setHorizontalHeaderLabels({"参数","值"});form->addRow(parameters);
        const auto point_value=[kind=draft.kind](const QString& key){return kind==5&&key.startsWith("Ctrl")&&!key.startsWith("CtrlCount");};
        const auto color_value=[kind=draft.kind](const QString& key){return (kind==22||kind==24||kind==25)&&(key.startsWith("Color")||key=="SpecifyColor");};
        for(int r=0;r<parameters->rowCount();++r){
            const auto& record=operation->parameters[r];const auto key=QString::fromLatin1(reinterpret_cast<const char*>(record.label.data()),record.label.size());
            auto* name=new QTableWidgetItem(key);name->setFlags(name->flags()&~Qt::ItemIsEditable);parameters->setItem(r,0,name);
            retas::Reader reader(record.payload);QString value;
            if(record.payload.size()==4)value=QString::number(reader.i32());
            else if(record.payload.size()==2)value=QString::number(reader.u16());
            else if(point_value(key)){const auto x=reader.i32(),y=reader.i32();value=QString("%1, %2").arg(x).arg(y);}
            else if(color_value(key))value=QString("%1").arg(reader.u64(),16,16,QChar('0'));
            else value=QString::number(reader.f64(),'g',17);
            auto* field=new QTableWidgetItem(value);field->setData(Qt::UserRole,value);
            if(key=="ListSize"||key.startsWith("ColorNum"))field->setFlags(field->flags()&~Qt::ItemIsEditable);
            parameters->setItem(r,1,field);
        }
        accept=[=]{auto candidate=*operation;candidate.common.selected=selected->isChecked();
            for(int r=0;r<parameters->rowCount();++r){
                const auto field=parameters->item(r,1);const auto value=field->text();
                if(value==field->data(Qt::UserRole).toString())continue;
                const auto key=parameters->item(r,0)->text();auto& bytes=candidate.parameters[r].payload;
                retas::Writer writer;bool ok{};
                if(bytes.size()==4)writer.i32(value.toInt(&ok));
                else if(bytes.size()==2)writer.u16(value.toUShort(&ok));
                else if(point_value(key)){const auto parts=value.split(',');bool a{},b{};
                    if(parts.size()==2){writer.i32(parts[0].trimmed().toInt(&a));writer.i32(parts[1].trimmed().toInt(&b));}ok=a&&b;}
                else if(color_value(key))writer.u64(value.toULongLong(&ok,16));
                else {const auto number=value.toDouble(&ok);ok=ok&&std::isfinite(number);writer.f64(number);}
                if(!ok)throw std::invalid_argument(("无效的参数："+key).toStdString());
                bytes=std::move(writer.data);candidate.common.own_setting=1;candidate.global_settings_resolved=true;
            }
            *operation=std::move(candidate);
        };
    }else return {};
    auto* problem=new QLabel(dialog);form->addRow(problem);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,dialog,[&]{try{accept();dialog->accept();}catch(const std::exception& e){problem->setText(QString::fromUtf8(e.what()));}});
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog||!alive)return {};
    return draft;
}
retas::BatchSetRuntime BatchPalette::runtime(){
    retas::BatchSetRuntime result;result.text_encoding=native_preferences_encoding();
    result.codecs=retas::default_batch_image_codecs(svd_import_settings());
    result.operation.use_millimeters=PreferenceSettings().value("PrefInfo/UseMmForTool",0).toBool();
    result.operation.size_unit=PreferenceSettings().value("Data/ChangeCelSizeDlg/ChangeSizeUnit",0).toInt();
    if(bucket_settings)result.fill.bucket=bucket_settings();
    result.fill.shift_provider=[](std::size_t,std::size_t){return QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);};
    result.fill.bucket_provider=[settings=result.fill.bucket](std::size_t){
        if(settings.active_bucket().use_light_line||settings.active_bucket().use_light_color)throw std::invalid_argument("连续填充的灯箱参考分支尚未接入；请关闭灯箱线稿和颜色参考。");
        return settings;
    };
    const QPointer<BatchPalette> alive(this);
    result.settings_provider=[alive](std::size_t,std::size_t,const auto& item)->std::optional<retas::BatchItemSlot>{
        return alive?alive->edit_item(item):std::nullopt;
    };
    return result;
}
void BatchPalette::run_files(){
    const auto row=lists_->currentRow();if(row<0)return;
    save();
    auto runtime=this->runtime();
    const auto& recipe=*set_.lists[row].list;
    if(recipe.items.empty())throw std::invalid_argument("集合没有输入步骤。");
    const auto* input=std::get_if<retas::BatchInputItem>(&recipe.items.front().value);
    const auto* output=std::get_if<retas::BatchOutputItem>(&recipe.items.back().value);
    if(input&&output&&output->source_kind==2&&pending_documents){
        QStringList files;
        if(input->source_kind==2&&sequence_paths)files=sequence_paths();
        else if(input->source_kind==0)for(const auto& p:input->files)files<<display(p);
        auto pending=pending_documents();
        for(const auto& path:pending){
            bool matched=std::ranges::any_of(files,[&](const auto& p){return QFileInfo(p)==QFileInfo(path);});
            if(input->source_kind==1)for(const auto& f:input->folders){
                const auto relative=QDir(display(f)).relativeFilePath(path);
                if(!QDir::isAbsolutePath(relative)&&relative!=".."&&!relative.startsWith("../"))matched=true;
            }
            if(matched)throw std::invalid_argument(("此画稿有未保存的编辑，请先保存再执行原位批处理："+path).toStdString());
        }
    }
    std::unique_ptr<retas::CelSequence> sequence;
    std::filesystem::path read_path;retas::Bytes read_bytes;
    if(input&&input->source_kind==2){
        const auto frames=sequence_paths?sequence_paths():QStringList{};
        const int current=frames.indexOf(current_path?current_path():QString{});
        if(current<0)throw std::invalid_argument("请在胶片浏览器中选择起始画稿。");
        retas::CelSequenceProviders providers;
        providers.load=[&](const auto& path,std::stop_token stop)->std::optional<retas::BatchDecodedImage>{
            const auto suffix=QFileInfo(ui_path(path)).suffix().toLower().toStdString();
            const auto* codec=runtime.codecs.find(suffix);
            if(!codec||!codec->decode||!std::filesystem::is_regular_file(std::filesystem::symlink_status(path))||
               std::filesystem::file_size(path)>retas::batch_set_max_bytes)throw std::invalid_argument("无法读取胶片画稿。");
            auto bytes=retas::read_file(path);auto loaded=codec->decode(suffix,bytes,stop);
            read_path=path;read_bytes=std::move(bytes);return loaded;
        };
        providers.save=[&](const auto& path,const auto& data,const auto& ctx,std::stop_token stop)->std::optional<retas::Bytes>{
            const auto suffix=QFileInfo(ui_path(path)).suffix().toLower().toStdString();
            const auto* codec=runtime.codecs.find(suffix);
            if(!codec||!codec->encode)throw std::invalid_argument("没有可用的画稿编码器。");
            auto output=codec->encode(suffix,data,ctx,stop);
            if(read_path!=path||!std::filesystem::is_regular_file(std::filesystem::symlink_status(path))||
               std::filesystem::file_size(path)!=read_bytes.size()||retas::read_file(path)!=read_bytes)
                throw std::runtime_error("画稿在批处理期间已改变。");
            retas::write_file_atomic(path,output);read_bytes=output;return output;
        };
        std::vector<std::filesystem::path> paths;for(const auto& file:frames)paths.push_back(native_path(file));
        auto first=providers.load(paths[current],{});sequence=std::make_unique<retas::CelSequence>(std::move(paths),current,std::move(*first),std::move(providers));
        runtime.sequence=sequence.get();
    }
    const auto notify=saved_frame;const QPointer<BatchPalette> alive(this);
    const auto frozen=set_;const auto result=retas::execute_batch_set_files(frozen,std::size_t(row),runtime);
    if(notify)for(const auto& file:result.files){
        if(!alive)return;
        if(file.saved&&file.output_path==file.path)notify(ui_path(file.path));
    }
    if(!alive)return;
    if(!result.completed)throw std::runtime_error(result.error.empty()?"批处理未完成。":result.error);
    status_->setText(QString("已处理 %1 个文件").arg(result.files.size()));
}
void BatchPalette::run(){
    const auto row=lists_->currentRow();if(row<0||!apply_current)return;
    save();const QPointer<BatchPalette> alive(this);
    const auto frozen=set_;const auto callback=apply_current;callback(frozen,std::size_t(row));
    if(alive)status_->setText("已应用到当前画稿。");
}
void BatchPalette::save(){
    if(!loaded_)return;
    if(dirty_)if(auto root=native_preferences_root()){
        retas::save_native_batch_set_preferences(*root,set_,{},native_preferences_encoding());dirty_=false;
    }
    PreferenceSettings saved;
    saved.setValue("BatchPaletteView/BatchPalette_CurrentSet",next_kind_);
    saved.setValue("BatchPaletteView/BatchPalette_CurrentSetList",lists_->currentRow());
    saved.setValue("BatchPaletteView/BatchPalette_Separate1",std::clamp(splitter_->mapTo(this,QPoint(0,splitter_->sizes().value(0))).y(),91,451));
}
}
