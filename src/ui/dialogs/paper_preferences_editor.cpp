#include "paper_preferences_editor.hpp"
#include "../preference_settings.hpp"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
namespace paintman {
PaperPreferencesEditor::PaperPreferencesEditor(retas::PaperPreferences p,QWidget* parent):QWidget(parent),papers_(std::move(p)){
    if(papers_.papers.empty())papers_=retas::default_paper_preferences();current_=std::clamp(papers_.current,0,int(papers_.papers.size()-1));edited_.resize(papers_.papers.size());
    setObjectName("paper-preferences");auto* root=new QVBoxLayout(this);auto* form=new QFormLayout;root->addLayout(form);
    list_=new QComboBox;list_->setObjectName("paper-presets");form->addRow("默认纸张",list_);name_=new QLineEdit;name_->setObjectName("paper-name");name_->setMaxLength(1024);form->addRow("名称",name_);
    dpi_=new QDoubleSpinBox;dpi_->setObjectName("paper-dpi");dpi_->setRange(37.5,1440);dpi_->setDecimals(3);form->addRow("分辨率 (dpi)",dpi_);
    auto* grid=new QGridLayout;root->addLayout(grid);grid->addWidget(new QLabel("尺寸"),0,0);grid->addWidget(new QLabel("数值"),0,1);grid->addWidget(new QLabel("单位"),0,2);grid->addWidget(new QLabel("像素基准 dpi"),0,3);
    const char* labels[]{"标准框宽","标准框高","左余白","上余白","右余白","下余白","TV 左余白","TV 上余白","TV 右余白","TV 下余白"};
    for(int i=0;i<10;++i){values_[i]=new QDoubleSpinBox;values_[i]->setObjectName(QString("paper-length-%1").arg(i));values_[i]->setRange(0,100000);values_[i]->setDecimals(5);
        references_[i]=new QDoubleSpinBox;references_[i]->setRange(.001,100000);references_[i]->setDecimals(3);units_[i]=new QComboBox;
        units_[i]->addItems({"px","cm","mm","in","6 in","pt","1/4 mm"});
        grid->addWidget(new QLabel(labels[i]),i+1,0);grid->addWidget(values_[i],i+1,1);grid->addWidget(units_[i],i+1,2);grid->addWidget(references_[i],i+1,3);
        connect(units_[i],&QComboBox::currentIndexChanged,this,[this,i](int unit){references_[i]->setEnabled(unit==0);});
    }
    auto* row=new QHBoxLayout;root->addLayout(row);auto* copy=new QPushButton("复制纸张"),*remove=new QPushButton("删除纸张");copy->setObjectName("paper-copy");remove->setObjectName("paper-delete");row->addWidget(copy);row->addWidget(remove);root->addStretch();
    refresh_list();show_current();
    connect(list_,&QComboBox::currentIndexChanged,this,[this](int index){if(index<0)return;store_current();selection_changed_=true;current_=index;show_current();});
    connect(copy,&QPushButton::clicked,this,[this]{if(papers_.papers.size()>=256)return;store_current();auto p=papers_.papers[current_];p.name+=" 副本";papers_.papers.push_back(std::move(p));edited_.push_back(true);selection_changed_=true;current_=int(papers_.papers.size()-1);refresh_list();show_current();});
    connect(remove,&QPushButton::clicked,this,[this]{if(papers_.papers.size()<=1)return;papers_.papers.erase(papers_.papers.begin()+current_);edited_.erase(edited_.begin()+current_);selection_changed_=true;current_=std::min(current_,int(papers_.papers.size()-1));refresh_list();show_current();});
}
void PaperPreferencesEditor::refresh_list(){const QSignalBlocker b(list_);list_->clear();for(const auto& p:papers_.papers)list_->addItem(QString::fromStdString(p.name));list_->setCurrentIndex(current_);}
void PaperPreferencesEditor::show_current(){const auto& p=papers_.papers[current_];name_->setText(QString::fromStdString(p.name));shown_name_=name_->text().toStdString();dpi_->setValue(std::isfinite(p.resolution)?p.resolution:144);shown_dpi_=dpi_->value();for(int i=0;i<10;++i){values_[i]->setValue(std::isfinite(p.lengths[i].value)?p.lengths[i].value:0);units_[i]->setCurrentIndex(p.lengths[i].unit);references_[i]->setValue(std::isfinite(p.lengths[i].reference)?p.lengths[i].reference:144);references_[i]->setEnabled(p.lengths[i].unit==0);shown_values_[i]=values_[i]->value();shown_units_[i]=units_[i]->currentIndex();shown_references_[i]=references_[i]->value();}}
void PaperPreferencesEditor::store_current(){auto& p=papers_.papers[current_];
    const auto assign=[&](auto& destination,auto shown,auto value){if(value!=shown){destination=value;edited_[current_]=true;}};
    assign(p.name,shown_name_,name_->text().toStdString());assign(p.resolution,shown_dpi_,dpi_->value());
    for(int i=0;i<10;++i){assign(p.lengths[i].value,shown_values_[i],values_[i]->value());assign(p.lengths[i].unit,shown_units_[i],units_[i]->currentIndex());assign(p.lengths[i].reference,shown_references_[i],references_[i]->value());}list_->setItemText(current_,name_->text());shown_name_=name_->text().toStdString();shown_dpi_=dpi_->value();for(int i=0;i<10;++i){shown_values_[i]=values_[i]->value();shown_units_[i]=units_[i]->currentIndex();shown_references_[i]=references_[i]->value();}}
retas::PaperPreferences PaperPreferencesEditor::value(){store_current();if(selection_changed_)papers_.current=current_;for(std::size_t i=0;i<papers_.papers.size();++i)if(edited_[i])(void)retas::paper_preference_base(papers_.papers[i]);return papers_;}
void PaperPreferencesEditor::reset(){papers_=retas::default_paper_preferences(native_preferences_encoding());current_=papers_.current;edited_.assign(papers_.papers.size(),true);selection_changed_=true;refresh_list();show_current();}
}
