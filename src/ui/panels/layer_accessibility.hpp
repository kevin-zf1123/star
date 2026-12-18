#pragma once
#include <QAccessible>
#include <QModelIndex>
namespace paintman {
class LayerTree;
void install_layer_accessibility(LayerTree* tree);
void notify_layer_accessibility(LayerTree* tree,const QModelIndex& index,QAccessible::Event type);
}
