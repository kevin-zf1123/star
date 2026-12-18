#pragma once
#include "retas/floating.hpp"
#include "retas/clipboard.hpp"
#include <QImage>
#include <QMimeData>
#include <optional>

namespace paintman {
struct NativeSelectionClipboard {
    std::shared_ptr<const retas::SelectionCopyPacket> packet;
    std::weak_ptr<retas::Document> source;
};
NativeSelectionClipboard& native_selection_clipboard();
std::shared_ptr<const retas::SelectionCopyPacket> prepare_native_paste(std::shared_ptr<const retas::SelectionCopyPacket>,const retas::DocumentData&);
struct SelectionClipboardExport {
    QImage image;
    retas::Rect image_bounds;
    // Preserve original 32/64-bit planes separately from the system image.
    std::shared_ptr<const retas::FloatingSelection> payload;
    // No-live CUT can publish this already prepared source cut after export.
    // A live floater instead needs a document-owned export-and-clear step.
    std::optional<retas::DocumentData> cut_remainder;
};
// QClipboard owns this object after setMimeData. The system image remains
// interoperable while an in-process paste can recover lossless planes.
class SelectionClipboardMimeData final : public QMimeData {
public:
    std::shared_ptr<const retas::FloatingSelection> payload;
    std::weak_ptr<retas::Document> source_document;
    explicit SelectionClipboardMimeData(const SelectionClipboardExport&,std::weak_ptr<retas::Document> source={});
};
// Allocation-free admission for the supported local and foreign raster
// clipboard paths. Execute still validates storage and resource budgets.
bool can_copy_selection(const retas::Document&) noexcept;
// Read-only export preparation. No target returns nullopt. Unsupported
// content, invalid coordinates/storage and resource failures throw before
// a caller publishes either the clipboard or a destructive document edit.
std::optional<SelectionClipboardExport> prepare_selection_clipboard(const retas::Document&);
SelectionClipboardExport prepare_selection_clipboard(const retas::DocumentData&,const retas::SelectionCopyPacket&);
}
