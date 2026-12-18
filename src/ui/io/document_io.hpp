#pragma once
#include "image_io.hpp"
#include "retas/file_workflow.hpp"
#include "retas/retas_resources.hpp"

namespace paintman {
struct DocumentFileState {
    QString source_path;
    QString sequence_path;
    QString extension;
    retas::SavedRasterBindings saved_rasters;
    ImageReadOptions read_options;
    ImageExportOptions write_options;
    bool white_background{}; // Per-document accepted image-save dialog state.
    std::optional<retas::RetasResourceArchive> resources;
    bool is_native() const {return extension=="cel"||extension=="dga";}
};
struct LoadedDocument {
    retas::DocumentData data;
    DocumentFileState file;
};
LoadedDocument load_document_file(const QString& path,ImageReadOptions options={});
void save_document_file(retas::Document& document,DocumentFileState& file,
                        const QString& path,retas::SavePolicy policy=retas::SavePolicy::LegacyCanonical,
                        const retas::PngWriteContext& png_context={});
}
