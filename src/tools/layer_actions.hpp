#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
std::vector<unsigned> layer_choices(const DocumentData&);
bool correction_layer(unsigned family);
std::uint64_t paper_tint(std::size_t index);
std::uint64_t next_paper(const DocumentData&);
Layer create_drawing_layer(const DocumentData&, unsigned family, const Bytes& name);
std::size_t plane_position(const Layer&, std::uint32_t type);
enum class FolderAction { Rename, Visible, Opacity, Blend, Ungroup, Label, Lock, MaskEnabled, InvertMask };
std::uint64_t create_folder(Document&, std::string name, bool empty = false, std::uint64_t parent = 0,
                            const ArtChecks* checked = nullptr);
void edit_folder(Document&, std::uint64_t id, FolderAction, unsigned value = 0, std::string name = {});
void duplicate_plane_entry(Document&, std::size_t layer, std::size_t index, std::size_t gap);
void transfer_plane_entry(Document&, std::size_t layer, std::size_t index, std::size_t destination, std::size_t gap,
                          bool copy);
// Both positions are in bottom-to-top order. An insertion gap is measured
// before detaching the source and can designate an empty folder.
void move_layer_entry(Document&, std::uint64_t folder, std::size_t layer, std::uint64_t destination, std::size_t gap,
                      bool copy = false);
enum class LayerAction {
    Reference,
    Draft,
    Lock,
    LockAlpha,
    Monochrome,
    Tint,
    Label,
    PlaneLabel,
    Blend,
    Opacity,
    AddMask,
    EnableMask,
    InvertMask,
    ApplyMask,
    DropMask,
    UpdateMask,
    Group,
    GroupBlend,
    GroupOpacity,
    GroupVisible,
    MergePlaneDown,
    MergeDown,
    TransferDown
};
const char* merge_down_label(const DocumentData&);
bool can_edit_layer(const Document&, LayerAction);
bool edit_layer(Document&, LayerAction, std::uint32_t value = 0);
bool set_layer_tone(Document&, ScreenTone);
std::optional<std::uint32_t> plane_label(const Plane&);

void create_filter_mask(fx::Node&, const Document&);
class MaskContact {
    struct State;
    std::unique_ptr<State> s_;

public:
    MaskContact(const Document&, const StrokeOptions&);
    ~MaskContact();
    void append(brush::Sample);
    Rect flush(bool release);
    const DocumentData& data() const;
    bool commit(Document&);
};
}  // namespace retas::studio
