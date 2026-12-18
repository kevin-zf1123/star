#include "cut_metadata_editor.hpp"
#include "../cut_folder_preferences.hpp"
#include "../cut_record_history.hpp"
#include "../main_window.hpp"
#include "../platform_paths.hpp"
#include "../panels/sequence_panel.hpp"
#include <QComboBox>
#include <QDateEdit>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include "retas/paper_preferences.hpp"
#include <QStandardPaths>

namespace paintman {
namespace {
QString decoded(const retas::Bytes& bytes,retas::NativePreferenceEncoding encoding){
    return QString::fromStdString(retas::decode_native_preference_text(bytes,encoding));
}
retas::Bytes encoded(QString text,retas::NativePreferenceEncoding encoding,std::size_t limit){
    text.replace("\r\n","\n").replace('\n',"\r\n");
    auto bytes=retas::encode_native_preference_text(text.toStdString(),encoding);
    if(bytes.size()>limit||text.contains(QChar::Null)||text.endsWith('\r'))
        throw std::invalid_argument("文字超过编码长度或包含无效字符。");
    return bytes;
}
std::uint32_t timestamp(QDateTime value){
    const auto seconds=value.toSecsSinceEpoch();
    if(!value.isValid()||seconds<0||seconds>=UINT32_MAX)throw std::invalid_argument("日期超出镜头文件可保存的范围。");
    return std::uint32_t(seconds);
}
}
bool edit_cut_metadata(QWidget* parent,retas::CutFolderRoot& root,const retas::CutFolderRootLoadSettings& settings,CutEdit edit){
    const bool info=edit==CutEdit::Information,progress=edit==CutEdit::Progress,direction=edit==CutEdit::Direction;
    const auto encoding=settings.metadata_encoding;
    const auto& archive=root.archive();
    PreferenceSettings saved;
    CutRecordHistory history(saved,info?"Data/TitleRecord/":"Data/NameRecord/");
    QPointer<QDialog> dialog=new QDialog(parent);
    const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setObjectName("cut-metadata-dialog");
    dialog->setWindowTitle(info?"镜头信息":progress?"工序进度":direction?"制作指示":"检查记录");
    auto* form=new QFormLayout(dialog);
    auto* choices=new QComboBox(dialog);
    choices->setObjectName("cut-entry");
    std::vector<std::pair<std::size_t,std::size_t>> categories;
    if(direction){
        choices->addItem("新建指示");
        for(const auto& item:archive.models)choices->addItem(decoded(item.text_54,encoding));
    }else if(!info){
        for(std::size_t group=0;group<archive.categories.size();++group)
            for(std::size_t row=0;row<archive.categories[group].size();++row){
                choices->addItem(decoded(archive.categories[group][row].name,{}));
                categories.emplace_back(group,row);
            }
        if(categories.empty())throw std::invalid_argument("此镜头没有工序。");
    }
    if(!info)form->addRow(direction?"指示":"工序",choices);else choices->hide();
    auto* name=new QComboBox(dialog);
    name->setObjectName("cut-record-name");
    name->setEditable(true);
    const auto populate=[&](QString current){
        name->clear();
        for(const auto& text:history.records)if(!text.isEmpty())name->addItem(text);
        name->setEditText(current);
    };
    populate({});
    form->addRow(info?"标题":"姓名",name);
    auto* records=new QPushButton(info?"编辑标题历史…":"编辑姓名历史…",dialog);
    form->addRow(records);
    QObject::connect(records,&QPushButton::clicked,dialog,[&]{
        const auto current=name->currentText();edit_cut_history(dialog,history,info);
        if(dialog)populate(current);
    });
    auto* date_enabled=new QCheckBox("已完成",dialog);
    auto* date=new QDateEdit(QDate::currentDate(),dialog);
    date->setCalendarPopup(true);
    if(progress){form->addRow(date_enabled);form->addRow("完成日期",date);}
    else{date_enabled->hide();date->hide();}
    QObject::connect(date_enabled,&QCheckBox::toggled,date,&QWidget::setEnabled);
    auto* status=new QComboBox(dialog);status->addItems({"–","OK","NG"});
    if(edit==CutEdit::Check)form->addRow("检查结果",status);else status->hide();
    auto* title=new QLineEdit(dialog);
    if(direction)form->addRow("指示标题",title);else title->hide();
    auto* memo=new QPlainTextEdit(dialog);
    if(!progress)form->addRow(direction?"说明":"备注",memo);else memo->hide();
    auto* path=new QLineEdit(dialog);
    std::array<QLineEdit*,3> colors{};
    QString chosen_host,chosen_native;
    if(direction){
        form->addRow("图像路径",path);
        auto* browse=new QPushButton("选择图像…",dialog);form->addRow(browse);
        QObject::connect(browse,&QPushButton::clicked,dialog,[&]{
            const auto selected=QFileDialog::getOpenFileName(dialog,"制作指示图像",ui_path(root.directory()));
            if(!dialog||selected.isEmpty())return;
            auto relative=QDir(ui_path(root.directory())).relativeFilePath(selected);
#ifdef Q_OS_WIN
            chosen_native=QDir::toNativeSeparators(selected);
#else
            chosen_native=relative.startsWith("../")?QString("Z:")+selected:QString::fromStdString(settings.model_root)+"/"+relative;
            chosen_native.replace('/','\\');
#endif
            chosen_host=selected;path->setText(chosen_native);
        });
        const char* labels[]{"标题颜色","文字颜色","背景颜色"};
        for(int i=0;i<3;++i){colors[i]=new QLineEdit(dialog);form->addRow(labels[i],colors[i]);}
    }else path->hide();
    const auto load=[&](int index){
        if(direction){
            const auto item=index>0?archive.models.at(index-1):retas::Mn6Model{};
            name->setEditText(decoded(item.text_60,encoding));title->setText(decoded(item.text_54,encoding));
            memo->setPlainText(decoded(item.text_6c,encoding));path->setText(decoded(item.image_path,{}));
            const std::uint32_t values[]{item.field_80,item.field_78,item.field_7c};
            for(int i=0;i<3;++i)colors[i]->setText(QString("%1").arg(values[i],6,16,QChar('0')));
        }else if(progress){
            const auto [group,row]=categories.at(index);
            const auto& entry=archive.categories[group][row];
            name->setEditText(decoded(entry.second_text,encoding));
            date_enabled->setChecked(entry.field_1c!=0);date->setEnabled(date_enabled->isChecked());
            date->setDate(entry.time==UINT32_MAX?QDate::currentDate():QDateTime::fromSecsSinceEpoch(entry.time).date());
        }
    };
    load(0);
    QObject::connect(choices,&QComboBox::currentIndexChanged,dialog,load);
    std::array<QLineEdit*,3> codes{};
    auto* length=new QSpinBox(dialog);
    auto* paper=new QComboBox(dialog);retas::PaperPreferences papers;
    if(info){
        const auto preferences=native_preferences_root();
        papers=preferences?retas::load_paper_preferences(*preferences,native_preferences_encoding()):retas::default_paper_preferences();
        paper->addItem("保留当前纸张");
        for(const auto& preset:papers.papers)paper->addItem(QString::fromStdString(preset.name));
        form->addRow("动画纸",paper);
    }else paper->hide();
    if(info){
        name->setEditText(decoded(archive.info.text_04,encoding));
        const retas::Bytes* source[]{&archive.info.text_10,&archive.info.text_1c,&archive.info.text_28};
        const char* labels[]{"集数","场景","镜头号"};
        for(int i=0;i<3;++i){codes[i]=new QLineEdit(decoded(*source[i],encoding),dialog);form->addRow(labels[i],codes[i]);}
        memo->setPlainText(decoded(archive.info.text_48,encoding));length->setRange(0,INT_MAX);
        length->setValue(archive.info.field_38);form->addRow("帧数",length);
    }else length->hide();
    auto* message=new QLabel(dialog);message->setWordWrap(true);form->addRow(message);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,[&]{
        try{
            const auto name_bytes=encoded(name->currentText(),encoding,info?255:direction?63:65535);
            std::function<void()> publish;
            if(info){
                const auto& old=archive.info;
                retas::CutFolderNewMetadata data;
                data.paper=old.base;data.paper_name=old.paper_name;data.text_04=name_bytes;
                data.text_10=encoded(codes[0]->text(),encoding,255);
                data.text_1c=encoded(codes[1]->text(),encoding,255);data.text_28=encoded(codes[2]->text(),encoding,255);
                data.text_48=encoded(memo->toPlainText(),encoding,65535);
                data.field_38=length->value();data.field_54=old.field_54;
                if(paper->currentIndex()>0){
                    const auto& preset=papers.papers.at(paper->currentIndex()-1);
                    (void)retas::paper_preference_base(preset);
                    data.paper_name=encoded(QString::fromStdString(preset.name),encoding,65535);
                    data.paper.dpi_bits=std::bit_cast<std::uint64_t>(preset.resolution);
                    for(int i=0;i<10;++i){const auto& len=preset.lengths[i];
                        data.paper.lengths[4+i]={std::bit_cast<std::uint64_t>(len.value),std::uint32_t(len.unit),std::bit_cast<std::uint64_t>(len.reference)};}
                    data.field_54=1;
                }
                publish=[&,data]{root.set_metadata(data);};
            }else if(direction){
                const auto row=choices->currentIndex()?std::optional<std::size_t>(choices->currentIndex()-1):std::nullopt;
                auto item=row?archive.models[*row]:retas::Mn6Model{};
                item.text_54=encoded(title->text(),encoding,127);item.text_60=name_bytes;
                item.text_6c=encoded(memo->toPlainText(),encoding,4095);
                if(item.text_54.empty()||item.text_60.empty()||item.text_6c.empty())throw std::invalid_argument("请输入标题、姓名和说明。");
                item.image_path=encoded(path->text(),{},65535);
                std::uint32_t* values[]{&item.field_80,&item.field_78,&item.field_7c};
                for(int i=0;i<3;++i){bool ok{};*values[i]=colors[i]->text().toUInt(&ok,16);if(!ok||*values[i]>0xffffff)throw std::invalid_argument("请输入六位十六进制颜色。");}
                auto locations=settings;
                if(!chosen_host.isEmpty()&&path->text()==chosen_native)
                    locations.model_locations.push_back({chosen_native.toStdString(),native_path(chosen_host)});
                publish=[&,row,item,locations]{root.set_direction(row,item,locations,timestamp(QDateTime::currentDateTime()));
#ifndef Q_OS_WIN
                    if(!chosen_host.isEmpty()&&path->text()==chosen_native&&chosen_native.startsWith("Z:")){
                        QSettings local;auto mappings=local.value("cut/model-locations").toMap();
                        mappings[chosen_native]=chosen_host;local.setValue("cut/model-locations",mappings);
                    }
#endif
                };
            }else{
                const auto [group,row]=categories.at(choices->currentIndex());
                if(progress){
                    const auto date_value=date_enabled->isChecked()?std::optional(timestamp(date->date().startOfDay())):std::nullopt;
                    publish=[&,group,row,name_bytes,date_value]{root.set_category_progress(group,row,name_bytes,date_value);};
                }else{
                    if(name_bytes.empty())throw std::invalid_argument("请输入检查人姓名。");
                    retas::Mn6CategoryChild entry{name_bytes,status->currentIndex(),encoded(memo->toPlainText(),encoding,65535),timestamp(QDateTime::currentDateTime())};
                    publish=[&,group,row,entry]{root.append_category_check(group,row,entry);};
                }
            }
            auto draft=history;draft.remember(name->currentText());
            QMap<QString,QVariant> values;draft.save(values);
            for(const auto& record:draft.records)(void)encoded(record,native_preferences_encoding(),32767);
            for(auto it=values.begin();it!=values.end();++it)saved.setValue(it.key(),it.value());
            flush_native_preferences();
            publish();dialog->accept();
        }catch(const std::exception& e){if(dialog)message->setText(QString::fromUtf8(e.what()));}
    });
    return dialog->exec()==QDialog::Accepted;
}

void MainWindow::edit_cut(const QString& command){
    const QPointer<MainWindow> alive(this);
    const auto closes=native_owner_closes_;closes->flush();
    const auto path=QFileDialog::getOpenFileName(this,"选择镜头信息文件",sequence_->current_directory(),"RETAS Cut (*.mn6)");
    if(!alive||path.isEmpty())return;
    auto settings=cut_folder_load_settings();
#ifdef Q_OS_WIN
    settings.model_root=native_path(path).parent_path().string();
#endif
    auto root=std::make_shared<retas::CutFolderRoot>(retas::CutFolderRoot::load(native_path(path),settings));
    if(!root->model_failures().empty())throw std::invalid_argument("部分制作指示无法读取，保存会丢失这些记录。");
    closes->add([root]{root->close();});
    const auto edit=command=="CUT_INFORMATION"?CutEdit::Information:command=="CUT_PROGRESS"?CutEdit::Progress:
                    command=="CUT_CHECK"?CutEdit::Check:CutEdit::Direction;
    edit_cut_metadata(this,*root,settings,edit);
    closes->flush();
}
}
