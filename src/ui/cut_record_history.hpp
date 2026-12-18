#pragma once
#include "preference_settings.hpp"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QVBoxLayout>

namespace paintman {
struct CutRecordHistory {
    QString prefix;
    QStringList records;
    bool fixed{};
    CutRecordHistory(const PreferenceSettings& saved,QString path):prefix(std::move(path)){
        const int count=std::clamp(saved.value(prefix+"RecCount",0).toInt(),0,10);
        for(int i=0;i<10;++i)records.append(i<count?saved.value(prefix+"Record"+QString::number(i+1)).toString():QString{});
        fixed=saved.value(prefix+"Fixed",0).toInt()!=0;
    }
    void remember(const QString& name){
        if(fixed||name.isEmpty())return;
        const int found=records.indexOf(name);
        records.removeAt(found>=0?found:9);
        records.prepend(name);
    }
    void save(QMap<QString,QVariant>& values)const{
        values[prefix+"RecCount"]=10;
        values[prefix+"Fixed"]=int(fixed);
        for(int i=0;i<10;++i)values[prefix+"Record"+QString::number(i+1)]=records[i];
    }
};
inline void edit_cut_history(QWidget* parent,CutRecordHistory& history,bool titles){
    QPointer<QDialog> dialog=new QDialog(parent);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("new-cut-title-history");dialog->setWindowTitle(titles?"标题历史":"姓名历史");auto* layout=new QVBoxLayout(dialog);auto* list=new QListWidget(dialog);list->setObjectName("title-history-records");for(const auto& text:history.records)if(!text.isEmpty()){auto* item=new QListWidgetItem(text,list);item->setFlags(item->flags()|Qt::ItemIsEditable);}layout->addWidget(list);auto* fixed=new QCheckBox("固定历史记录",dialog);fixed->setObjectName("title-history-fixed");fixed->setChecked(history.fixed);layout->addWidget(fixed);auto* row=new QHBoxLayout;layout->addLayout(row);
    for(const auto* label:{"添加","删除","上移","下移"}){auto* button=new QPushButton(label,dialog);row->addWidget(button);QObject::connect(button,&QPushButton::clicked,dialog,[dialog,list,label,titles]{const QString command=label;const int selected=list->currentRow();if(command=="添加"){if(list->count()>=10)return;auto* item=new QListWidgetItem(titles?"新标题":"姓名",list);item->setFlags(item->flags()|Qt::ItemIsEditable);list->setCurrentItem(item);list->editItem(item);}else if(command=="删除"){delete list->takeItem(selected);}else if(selected>=0){const int next=selected+(command=="上移"?-1:1);if(next<0||next>=list->count())return;auto* item=list->takeItem(selected);list->insertItem(next,item);list->setCurrentItem(item);}});}
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addWidget(buttons);QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);if(dialog->exec()!=QDialog::Accepted||!dialog)return;history.records.clear();for(int i=0;i<list->count()&&i<10;++i)history.records.append(list->item(i)->text());while(history.records.size()<10)history.records.append(QString{});history.fixed=fixed->isChecked();
}
}
