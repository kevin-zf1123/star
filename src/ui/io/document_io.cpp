#include "document_io.hpp"
#include "../preference_settings.hpp"
#include "text_render.hpp"
#include "../platform_paths.hpp"
#include "retas/legacy_text.hpp"
#include <QFileInfo>

namespace paintman {
LoadedDocument load_document_file(const QString& path,ImageReadOptions options){
    auto raw=std::make_shared<const retas::Bytes>(retas::read_file(native_path(path)));
    DocumentFileState file;file.source_path=QFileInfo(path).absoluteFilePath();file.sequence_path=file.source_path;
    file.extension=QFileInfo(path).suffix().toLower();file.read_options=options;
    retas::DocumentData data;
    if(file.is_native())data=retas::decode_cel(*raw);
    else{
        auto image=decode_image(file.extension,*raw,options);
        file.resources=retas::decode_retas_resource_archive(*raw);
        if(file.resources){
            auto restored=retas::restore_retas_raster_document(image,*file.resources);
            data=std::move(restored.document);
            data.unrestored_external_content=restored.resources.has_unrestored_semantics();
        }else{
            data=retas::make_document(image.width,image.height,image.depth,image.resolution);
            data.active_plane()->raster=std::move(image);data.active_plane()->pixels_changed=true;
        }
        if(file.extension=="tga"&&raw->size()>=18){
            file.write_options.tga.compressed=(*raw)[2]==10||(*raw)[2]==11;
            file.write_options.tga.depth=(*raw)[16]==32?32:24;
        }
        if((file.extension=="bmp"||file.extension=="dib")&&raw->size()>=30)
            file.write_options.bmp_force24=(*raw)[28]!=32;
    }
    prepare_text_rasters(data);
    file.saved_rasters=retas::saved_raster_bindings(data,!file.is_native());
    data.original=std::move(raw);data.original_content.reset();data.original_content=std::make_shared<const retas::DocumentData>(data);return {std::move(data),std::move(file)};
}
void save_document_file(retas::Document& document,DocumentFileState& file,
                        const QString& path,retas::SavePolicy policy,const retas::PngWriteContext& png_context){
    if(policy==retas::SavePolicy::ExactRaw){
        if(!document.can_save_exact())throw std::logic_error("原始字节另存要求画稿内容与载入或上次保存时一致。");
        retas::write_file_atomic(native_path(path),*document.data.original);return;
    }
    const auto extension=QFileInfo(path).suffix().toLower();
    std::optional<int> compression;
    if(extension=="cel"||extension=="dga"){compression=PreferenceSettings().value("PrefInfo/CelCompressLevel",6).toInt();if(*compression < -1||*compression > 9)throw std::invalid_argument("Invalid native compression level");}
    const bool v5=compression&&PreferenceSettings().value("PrefInfo/RETASv5Compatible",0).toInt()!=0;
    retas::NativePreviewOptions preview{v5,extension=="dga"&&PreferenceSettings().value("PrefInfo/ThickenTooThinLine",0).toInt()!=0};
#ifdef Q_OS_MACOS
    preview.platform=retas::StylosInputPlatform::MacI386;
#endif
    if(v5&&document.has_floating_selection()){
        auto target=document.data;target.dga=extension=="dga";
        (void)retas::encode_cel(target,policy,false,compression,preview);
    }
    document.finalize_floating_selection();
    auto destination=native_path(path);
    auto next_file=file;next_file.source_path=QFileInfo(path).absoluteFilePath();next_file.extension=extension;
    next_file.saved_rasters=retas::saved_raster_bindings(document.data,true);
    static_assert(std::is_nothrow_swappable_v<DocumentFileState>);
    if(extension=="cel"||extension=="dga"){
        next_file.resources.reset();document.save(destination,policy,compression,preview);std::swap(file,next_file);return;
    }
    if(document.data.has_unrendered_content())throw std::logic_error("文件含有尚未恢复的平面，无法完整保存；可以使用原始字节无损另存");
    const auto generation=document.state_generation();const auto snapshot=document.data;
    auto image=retas::render_retas_image_base(snapshot,extension=="png"&&file.write_options.png_16bit?64:32,file.white_background);
    auto guarded_context=png_context;
    guarded_context.cancelled=[&]{return document.state_generation()!=generation||(png_context.cancelled&&png_context.cancelled());};
    auto bytes=encode_image(extension,image,file.write_options,guarded_context);
    if(document.state_generation()!=generation)throw std::logic_error("保存期间画稿已改变，请重新保存。");
    auto prepared=retas::prepare_retas_image_resources(snapshot,file.resources?&*file.resources:nullptr);
    if(!prepared.can_write_compatible())throw std::logic_error("画稿包含尚未支持重新生成的 RETAS 资源，无法完整保存");
    bytes=retas::rewrite_retas_resource_archive(bytes,prepared.updates);
    auto original=std::make_shared<const retas::Bytes>(std::move(bytes));
    next_file.resources=retas::decode_retas_resource_archive(*original);
    auto saved_data=document.data;saved_data.original=original;saved_data.original_content.reset();
    auto baseline=std::make_shared<const retas::DocumentData>(std::move(saved_data));
    retas::write_file_atomic(destination,*original);
    document.mark_saved(std::move(destination),std::move(original),std::move(baseline));
    std::swap(file,next_file);
}
}
