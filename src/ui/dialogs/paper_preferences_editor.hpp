#pragma once
#include "retas/paper_preferences.hpp"
#include <QWidget>
#include <array>
#include <algorithm>
class QComboBox;class QLineEdit;class QDoubleSpinBox;
namespace paintman {
class PaperPreferencesEditor final:public QWidget {
    retas::PaperPreferences papers_;
    int current_{};
    QComboBox* list_{};QLineEdit* name_{};QDoubleSpinBox* dpi_{};
    std::array<QDoubleSpinBox*,10> values_,references_;
    std::array<QComboBox*,10> units_;
    std::array<double,10> shown_values_,shown_references_;
    std::array<int,10> shown_units_;
    double shown_dpi_{};
    std::string shown_name_;
    std::vector<bool> edited_;
    bool selection_changed_{};
    void store_current();void show_current();void refresh_list();
public:
    explicit PaperPreferencesEditor(retas::PaperPreferences,QWidget* parent=nullptr);
    retas::PaperPreferences value();
    void reset();
    bool modified() const {return selection_changed_||std::ranges::any_of(edited_,[](bool v){return v;});}
};
}
