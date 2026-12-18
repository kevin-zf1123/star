#include "layer_move_options.hpp"
#include <QButtonGroup>
#include <QLabel>
#include <QRadioButton>
#include <QVBoxLayout>

namespace paintman {
LayerMoveOptions::LayerMoveOptions(QWidget* parent):QWidget(parent){
    setObjectName("layer-move-options");
    auto* layout=new QVBoxLayout(this);
    layout->addWidget(new QLabel("移动目标"));
    targets_=new QButtonGroup(this);
    for(const auto& target:std::initializer_list<std::pair<int,const char*>>{{0,"所选图层"},{1,"网格"},{2,"参考线"}}){
        auto* button=new QRadioButton(QString::fromUtf8(target.second));
        button->setObjectName(QString("layer-move-target-%1").arg(target.first));
        targets_->addButton(button,target.first);layout->addWidget(button);
    }
    targets_->button(0)->setChecked(true);
    auto* note=new QLabel("拖动移动位置；Shift 锁定方向。方向键微移，Shift 加方向键加大步长。");
    note->setWordWrap(true);layout->addWidget(note);layout->addStretch();
    connect(targets_,&QButtonGroup::idClicked,this,[this](int target){
        settings_.target=static_cast<retas::LayerMoveTarget>(target);publish();
    });
}
void LayerMoveOptions::publish(){const auto notify=changed;if(notify)notify();}
int LayerMoveOptions::option_state(std::uint32_t id) const {return id==2504?1:2;}
retas::CommandOutcome LayerMoveOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    settings_.target=static_cast<retas::LayerMoveTarget>((static_cast<int>(settings_.target)+1)%3);
    targets_->button(static_cast<int>(settings_.target))->setChecked(true);
    publish();return {true,true,{}};
}
// The original kind-28 provider has empty load/save slots. Target mode is
// shared by the live views, but intentionally has no persistent preference.
}
