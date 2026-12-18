#pragma once
#include "retas/application_preferences.hpp"
#include <QDialog>
#include <functional>
#include <vector>

namespace paintman {
class PaperPreferencesEditor;
class PreferencesDialog final : public QDialog {
    retas::ApplicationPreferences values_;
    PaperPreferencesEditor* papers_{};
    struct Control {std::function<void()> read,reset;};
    std::vector<Control> controls_;
public:
    explicit PreferencesDialog(QWidget* parent=nullptr);
    void apply(); // validates and stores before notifying the application
    std::function<void()> applied;
};
}
