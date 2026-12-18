#pragma once

#include "retas/palette.hpp"

#include <QWidget>

#include <functional>
#include <memory>

class QString;

namespace paintman {

class ColorPalette final : public QWidget {
    struct Impl;
    std::unique_ptr<Impl> impl_;

public:
    explicit ColorPalette(QWidget* parent = nullptr);
    ~ColorPalette() override;

    std::function<void(retas::Pixel)> current_color_changed;
    std::function<void(retas::Pixel)> alternate_color_changed;
    std::function<void(bool)> active_slot_changed;

    // Existing current-color API is the primary/foreground service slot.
    void set_current_color(retas::Pixel color);
    retas::Pixel current_color() const;
    void set_alternate_color(retas::Pixel color);
    retas::Pixel alternate_color() const;
    void set_alternate_active(bool active);
    bool alternate_active() const;

    // PaintMan's digit bank is ten entries wide: 1..9 select offsets 0..8,
    // and 0 selects offset 9. Tab and next_group() advance through all eight banks.
    void activate_digit(int digit);
    void next_group();
    int current_group() const;
    int selected_swatch() const;

    void activate_swatch(std::size_t index, bool assign_current = false);
    void set_swatch(std::size_t index, retas::Pixel color);
    void move_swatch(std::size_t from, std::size_t to);
    void clear_active_palette();
    void restore_active_defaults();

    int add_collection(const QString& name);
    bool remove_collection(int index);
    bool rename_collection(int index, const QString& name);
    bool set_active_collection(int index);
    int active_collection() const;
    int collection_count() const;
    QString collection_name(int index) const;
    const retas::Palette80& active_palette() const;

    bool import_file(const QString& path, QString* error = nullptr);
    bool export_file(const QString& path, retas::PaletteSavePolicy policy,
                     QString* error = nullptr, QString* actual_path = nullptr) const;
};

} // namespace paintman
