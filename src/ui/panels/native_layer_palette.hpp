#pragma once
#include "layer_tree.hpp"
#include "../preference_settings.hpp"
#include <QCheckBox>
#include <QDataStream>
#include <QIODevice>
#include <QShowEvent>
#include <QResizeEvent>
#include <QTimer>
#include <QMap>
#include <QPointer>
#include <QScopeGuard>
#include <memory>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>
namespace paintman {
class NativeLayerPalette final : public QWidget {
    LayerTree *layers_,*planes_;QSplitter* splitter_;QCheckBox* split_;int height_{85};QByteArray signature_;QMap<int,bool> expanded_;bool positioning_{},refreshing_{},refresh_pending_{};
    void apply_height(){if(!split_->isChecked()||!isVisible()||positioning_)return;positioning_=true;const int available=std::max(0,splitter_->height()-splitter_->handleWidth());splitter_->setSizes({std::min(height_,available),std::max(0,available-height_)});positioning_=false;}
protected:
    void showEvent(QShowEvent* event)override{QWidget::showEvent(event);QTimer::singleShot(0,this,[this]{apply_height();});}
    void resizeEvent(QResizeEvent* event)override{QWidget::resizeEvent(event);QTimer::singleShot(0,this,[this]{apply_height();});}
public:
    explicit NativeLayerPalette(QWidget* parent=nullptr):QWidget(parent){
        setObjectName("layer-palette");PreferenceSettings settings;height_=std::clamp(settings.value("Data/LayerPalette/LayerViewHeight",85).toInt(),0,4096);
        auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);split_=new QCheckBox("图层／平面分栏",this);split_->setObjectName("layer-palette-split");split_->setChecked(settings.value("workspace/layer-palette-split",settings.contains("Data/LayerPalette/LayerViewHeight")).toBool());layout->addWidget(split_);
        splitter_=new QSplitter(Qt::Vertical,this);splitter_->setObjectName("layer-palette-splitter");splitter_->setHandleWidth(12);layers_=new LayerTree(splitter_);planes_=new LayerTree(splitter_);planes_->setObjectName("active-plane-tree");layers_->setMinimumHeight(1);planes_->setMinimumHeight(1);splitter_->addWidget(layers_);splitter_->addWidget(planes_);layout->addWidget(splitter_);planes_->setVisible(split_->isChecked());splitter_->setStretchFactor(0,0);splitter_->setStretchFactor(1,1);splitter_->setSizes({height_,200});
        connect(splitter_,&QSplitter::splitterMoved,this,[this](int position,int){if(split_->isChecked()&&!positioning_)height_=position;});connect(split_,&QCheckBox::toggled,this,[this](bool value){if(value){expanded_.clear();for(int i=0;i<layers_->topLevelItemCount();++i){const auto* row=layers_->topLevelItem(i);expanded_[row->data(0,Qt::UserRole).toInt()]=row->isExpanded();}}else if(!splitter_->sizes().isEmpty())height_=splitter_->sizes()[0];const QPointer<NativeLayerPalette> alive(this);planes_->setVisible(value);if(!alive)return;refresh();if(!alive)return;if(value)apply_height();else for(int i=0;i<layers_->topLevelItemCount();++i){auto* row=layers_->topLevelItem(i);row->setExpanded(expanded_.value(row->data(0,Qt::UserRole).toInt(),false));if(!alive)return;}});
    }
    ~NativeLayerPalette()override{
        layers_->model()->blockSignals(true);planes_->model()->blockSignals(true);
        // Qt's tree model still uses its sorting guard after modelReset emits.
        // A notification may destroy this owner, so retire that subtree after
        // the current notification stack has unwound.
        splitter_->setParent(nullptr);splitter_->hide();splitter_->deleteLater();
    }
    LayerTree* layers()const{return layers_;}LayerTree* planes()const{return planes_;}
    void save()const{PreferenceSettings settings;settings.setValue("workspace/layer-palette-split",split_->isChecked());settings.setValue("Data/LayerPalette/LayerViewHeight",split_->isChecked()&&!splitter_->sizes().isEmpty()?splitter_->sizes()[0]:height_);}
    void refresh(){
        if(refreshing_){refresh_pending_=true;return;}
        refreshing_=true;refresh_pending_=false;const QPointer<NativeLayerPalette> alive(this);
        const auto finish=qScopeGuard([alive]{if(!alive)return;alive->refreshing_=false;if(alive->refresh_pending_)QTimer::singleShot(0,alive,[alive]{if(alive)alive->refresh();});});
        // Model and accessibility notifications remain enabled. They may delete
        // the palette or request another refresh while either tree changes.
        struct Signals {QPointer<QObject> object;bool previous;explicit Signals(QObject* value):object(value),previous(value->blockSignals(true)){}~Signals(){if(object)object->blockSignals(previous);}};
        const Signals master(layers_),slave(planes_);
        const auto valid=[&]{return bool(alive);};
        std::unique_ptr<QTreeWidgetItem> snapshot;int current_index=-1;
        for(int i=0;i<layers_->topLevelItemCount();++i)if(layers_->topLevelItem(i)->data(1,LayerTree::CurrentLayerRole).toBool()){snapshot.reset(layers_->topLevelItem(i)->clone());current_index=i;break;}
        if(split_->isChecked())for(int i=0;i<layers_->topLevelItemCount();++i){layers_->topLevelItem(i)->setExpanded(false);if(!valid())return;}
        layers_->setItemsExpandable(!split_->isChecked());if(!valid())return;
        if(current_index>=0&&split_->isChecked()){layers_->setCurrentItem(layers_->topLevelItem(current_index),LayerTree::NameColumn);if(!valid())return;}
        QByteArray signature;QDataStream stream(&signature,QIODevice::WriteOnly);if(snapshot){stream<<snapshot->data(0,Qt::UserRole).toInt()<<snapshot->childCount();for(int i=0;i<snapshot->childCount();++i)stream<<snapshot->child(i)->text(2)<<snapshot->child(i)->data(0,Qt::UserRole+1).toInt();}
        if(signature!=signature_){
            signature_.clear();planes_->clear();if(!valid())return;
            if(snapshot){planes_->addTopLevelItem(snapshot->clone());if(!valid())return;planes_->setRootIndex(planes_->model()->index(0,0));if(!valid())return;}
            signature_=signature;
        }
        if(!snapshot||!planes_->topLevelItemCount())return;
        QTreeWidgetItem* selected{};
        for(int i=0;i<snapshot->childCount();++i){
            const auto* source=snapshot->child(i);auto* destination=planes_->topLevelItem(0)->child(i);if(!destination){refresh_pending_=true;return;}
            destination->setCheckState(0,source->checkState(0));if(!valid())return;
            destination->setFlags(source->flags());if(!valid())return;
            for(int column=0;column<3;++column){
                destination->setText(column,source->text(column));if(!valid())return;
                destination->setToolTip(column,source->toolTip(column));if(!valid())return;
                for(int role=Qt::UserRole;role<=LayerTree::SelectionEnabledRole;++role){destination->setData(column,role,source->data(column,role));if(!valid())return;}
            }
            if(source->data(1,LayerTree::CurrentLayerRole).toBool())selected=destination;
        }
        if(planes_->currentItem()!=selected)planes_->setCurrentItem(selected,LayerTree::NameColumn);
    }
};
}
