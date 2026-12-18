#pragma once
#include "retas/score_workflow.hpp"
#include <QMap>
#include <QVariant>
#include <optional>
class QWidget;
namespace paintman {
struct NewCutSelection {
    std::filesystem::path parent;
    retas::CutFolderNewSettings settings;
    retas::CutFolderScoreOptions score;
    QMap<QString,QVariant> preferences;
    void save_preferences()const;
};
std::optional<NewCutSelection> choose_new_cut(QWidget*);
}
