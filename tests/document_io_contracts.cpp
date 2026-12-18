#include "retas/model_thumbnail.hpp"
#include "io/document_io.hpp"
#include "retas/floating.hpp"
#include "platform_paths.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class F> void rejects(F&& f,const char* message){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,message);}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);QTemporaryDir temp;if(!temp.isValid())return 1;
    using namespace retas;using namespace paintman;
    try{
        {
            Raster image(16,16,32,144);
            for(int y=0;y<16;++y)for(int x=0;x<16;++x)image.set_pixel(x,y,Pixel::rgba8(20,40,60));
            const auto input=temp.filePath("thumbnail-source.tga"),output=temp.filePath("thumbnail-edited.tga");
            write_file_atomic(native_path(input),store_model_thumbnail(encode_tga(image),make_model_thumbnail(image)));
            auto loaded=load_document_file(input);
            check(!loaded.data.has_unrendered_content()&&loaded.data.composite().same_pixels(image),"valid FF07 is auxiliary preview, not unrestored artwork");
            Document edited(std::move(loaded.data));
            edited.transact("recolor",[](auto& data){for(int y=0;y<16;++y)for(int x=0;x<16;++x)data.active_plane()->raster->set_pixel(x,y,Pixel::rgba8(90,80,70));});
            save_document_file(edited,loaded.file,output);
            const auto thumbnail=read_model_thumbnail(read_file(native_path(output)),ModelThumbnailContainer::Generic);
            check(thumbnail&&thumbnail->image&&thumbnail->image->pixel(0,0)==Pixel::rgba8(90,80,70),"compatible image save regenerates FF07 from edited artwork");
            check(!load_document_file(output).data.has_unrendered_content(),"regenerated FF07 reopens as complete artwork");
            Bytes oversized(18,0);oversized[12]=oversized[14]=0xff;oversized[13]=oversized[15]=0x7f;oversized[16]=32;
            const std::array<RetasResourceUpdate,1> updates{{{retas_resource_model_thumbnail,oversized}}};
            const auto malformed=rewrite_retas_resource_archive(encode_tga(image),updates);
            write_file_atomic(native_path(input),malformed);auto retained=load_document_file(input);
            check(retained.data.has_unrendered_content(),"oversized FF07 dimensions retain the image as unrestored content");
            Document retained_document(std::move(retained.data));save_document_file(retained_document,retained.file,output,SavePolicy::ExactRaw);
            check(read_file(native_path(output))==malformed,"oversized FF07 retains exact input bytes through ExactRaw");
        }
        for(const QString extension:{QString("cel"),QString("tga")}){
            Document candidate(make_document(2,2));candidate.data.active_plane()->raster->set_pixel(1,1,Pixel::rgba8(5,6,7));DocumentFileState file;file.extension=extension;
            const auto saved=temp.filePath("raw-state."+extension),exact=temp.filePath("raw-copy."+extension);
            save_document_file(candidate,file,saved);check(candidate.can_save_exact(),"successful native/external save publishes its raw content baseline");
            auto p=candidate.layer_properties(0);p.opacity=37;candidate.set_layer_properties(0,p,"opacity");save_document_file(candidate,file,saved);
            const auto bytes=read_file(native_path(saved));write_file_atomic(native_path(exact),ascii("sentinel"));candidate.undo();
            check(!candidate.modified()&&!candidate.can_save_exact(),"clean native Property Undo is not proof of raw content identity");
            rejects([&]{save_document_file(candidate,file,exact,SavePolicy::ExactRaw);},"ExactRaw rejects clean-but-different property state");
            rejects([&]{candidate.save(native_path(exact),SavePolicy::ExactRaw);},"core raw writer also rejects clean-but-different state");
            check(read_file(native_path(exact))==ascii("sentinel"),"rejected raw copy preserves its destination");
            candidate.redo();check(candidate.can_save_exact(),"redo restoring saved properties recovers ExactRaw eligibility");
            save_document_file(candidate,file,exact,SavePolicy::ExactRaw);check(read_file(native_path(exact))==bytes,"accepted raw copy is byte-identical");
            candidate.transact("equal pixel history",[](auto&){});save_document_file(candidate,file,saved);const auto newest=candidate.data.original;candidate.undo();
            check(candidate.data.original==newest&&candidate.can_save_exact(),"pixel Undo retains the newest raw byte identity and permits truly unchanged content");candidate.redo();
            candidate.data.layers[0].common.flags[2]=-7;candidate.data.layers[0].current_plane=-1;
            check(candidate.can_save_exact(),"session target and selection changes preserve raw-copy eligibility");
            candidate.set_visibility(0,{},false,false);check(!candidate.modified()&&!candidate.can_save_exact(),"clean activation visibility changes still invalidate raw contents");
            candidate.set_visibility(0,{},true,false);check(candidate.can_save_exact(),"restored visibility recovers raw-copy eligibility");
            const auto clean_raster=*candidate.data.layers[0].planes[0].raster;
            candidate.data.layers[0].planes[0].raster->set_pixel(0,0,Pixel::rgba8(1,2,3));
            check(!candidate.can_save_exact(),"copy-on-write baseline detects direct pixel mutation without a dirty token");
            const auto original=candidate.data.original;const auto blocked=temp.filePath("raw-blocked."+extension);std::filesystem::create_directory(native_path(blocked));
            rejects([&]{save_document_file(candidate,file,blocked);},"replacement failure occurs after preparing the candidate baseline");
            check(candidate.data.original==original&&!candidate.can_save_exact(),"failed replacement cannot publish a new raw content baseline");
            candidate.data.layers[0].planes[0].raster=clean_raster;check(candidate.can_save_exact(),"failed save retains the previous paired contents after pixels are restored");
        }
        {
            Document d(make_document(2,2));DocumentFileState file;file.extension="cel";
            d.insert_layer(1,d.data.layers[0],"add");save_document_file(d,file,temp.filePath("raw-add.cel"));d.undo();
            check(!d.modified()&&!d.can_save_exact(),"saved Add Undo cannot emit stale two-layer original bytes");d.redo();check(d.can_save_exact(),"Add redo can recover raw content despite its dirty token");
            d.delete_layers({1},"delete");save_document_file(d,file,temp.filePath("raw-delete.cel"));d.undo();
            check(!d.modified()&&!d.can_save_exact(),"saved Delete Undo cannot emit stale one-layer bytes");
        }
        {
            auto data=make_document(2,2);data.original=std::make_shared<const Bytes>(ascii("opaque bytes"));data.unrestored_external_content=true;
            data.layers[0].opaque=true;data.layers[0].opaque_record=ascii("unknown record");data.layers[0].common.resolution=std::numeric_limits<double>::quiet_NaN();
            data.original_content=std::make_shared<const DocumentData>(data);
            Document unknown(std::move(data));check(unknown.can_save_exact(),"untouched unknown content with nonfinite metadata stays eligible without encoding or rendering");
            unknown.data.layers[0].opaque_record.push_back(1);check(!unknown.can_save_exact(),"unknown payload edits invalidate raw-copy eligibility");
        }
        {
            const auto raw=encode_cel(make_document(2,2));auto decoded=decode_cel(raw);Document source(decoded);
            check(source.can_save_exact(),"native decoder establishes the raw-content pair");
            decoded.layers[0].common.opacity=37;Document changed(decoded);
            check(!changed.can_save_exact(),"editing decoded values before document construction does not rebase original bytes");
            auto copy=changed;Document value_copy(changed.data);check(!copy.can_save_exact()&&!value_copy.can_save_exact(),"document and data copies retain the old baseline instead of blessing changed content");
            auto forged=make_document(2,2);forged.original=std::make_shared<const Bytes>(raw);Document unpaired(std::move(forged));
            check(!unpaired.can_save_exact(),"bare original bytes without decoder provenance do not authorize raw-copy");
        }
        Raster image(17,5);const auto red=Pixel::rgba8(255,0,0),blue=Pixel::rgba8(0,0,255),black=Pixel::rgba8(0,0,0);
        image.set_pixel(0,0,black);image.set_pixel(8,2,red);image.set_pixel(16,4,Pixel::rgba8(20,50,100,127));
        auto keyed=make_document(2,1);keyed.active_plane()->raster->set_pixel(0,0,blue);keyed.active_plane()->raster->set_pixel(1,0,blue);
        auto overlay=make_document(2,1).layers.front();overlay.planes[0].common.opacity_mode=5;
        overlay.planes[0].raster->set_pixel(0,0,Pixel::rgba8(255,255,255));
        overlay.planes[0].raster->set_pixel(1,0,Pixel::rgba8(254,254,254));keyed.layers.push_back(overlay);
        const auto keyed_pixels=keyed.composite();
        check(keyed_pixels.pixel(0,0)==blue&&keyed.composite_pixel(0,0)==blue,"white-keyed plane leaves underlying color visible");
        check(keyed_pixels.pixel(1,0)==Pixel::rgba8(254,254,254)&&keyed.composite_pixel(1,0)==keyed_pixels.pixel(1,0),"near-white remains painted in both compositors");
        check(keyed.layers[1].planes[0].raster->pixel(0,0).a==65535,"white-key display does not rewrite stored pixel alpha");
        auto offset=make_document(2,2);offset.active_plane()->raster->set_pixel(1,1,red);
        for(const auto extreme:{std::numeric_limits<int>::min(),std::numeric_limits<int>::max()}){
            offset.layers[0].common.x=extreme;offset.layers[0].common.y=extreme;
            offset.active_plane()->common.x=extreme;offset.active_plane()->common.y=extreme;
            check(offset.composite().pixel(1,1).a==0&&offset.composite_pixel(1,1).a==0,"untrusted extreme plane offsets clip without overflow");
        }
        const auto path=temp.filePath("原稿.tga");const auto raw=encode_tga(image,{false,32});write_file_atomic(native_path(path),raw);
        const auto snapshot=read_file(native_path(path));auto replacement=image;replacement.set_pixel(8,2,blue);
        write_file_atomic(native_path(path),encode_tga(replacement,{false,32}));
        check(decode_image("tga",snapshot).pixel(8,2)==red&&read_image_file(path).pixel(8,2)==blue,"immutable decode stays paired with its captured bytes after external replacement");
        const auto png_snapshot=encode_image("png",image);
        check(decode_image("png",png_snapshot).same_pixels(image),"Qt codecs decode the same immutable byte snapshot");
        for(const auto extension:{"raw","yuv","unknown","jpg"})
            rejects([&]{decode_image(extension,png_snapshot);},"import rejects unavailable directions and mismatched codec signatures");
        write_file_atomic(native_path(path),raw);
        auto loaded=load_document_file(path);Document doc(std::move(loaded.data));doc.path=native_path(path);
        check(!doc.modified()&&!loaded.file.is_native(),"raster open starts clean with external format identity");
        check(loaded.file.write_options.tga.depth==32&&!loaded.file.write_options.tga.compressed,"TGA save keeps source bit depth and compression");
        const auto exact=temp.filePath("字节另存.tga");save_document_file(doc,loaded.file,exact,SavePolicy::ExactRaw);
        check(read_file(native_path(exact))==raw&&doc.path==native_path(path),"unchanged raw copy is exact and does not rebind");
        doc.transact("paint",[blue](DocumentData& d){d.active_plane()->raster->set_pixel(8,2,blue);d.active_plane()->pixels_changed=true;});
        rejects([&]{save_document_file(doc,loaded.file,exact,SavePolicy::ExactRaw);},"edited raw copy is rejected");
        check(read_file(native_path(exact))==raw,"failed raw copy preserves previous target");
        const auto saved=temp.filePath("上色.tga");save_document_file(doc,loaded.file,saved);
        check(!doc.modified()&&doc.can_undo()&&doc.path==native_path(saved),"external save marks revision while preserving undo");
        check(loaded.file.source_path==saved&&loaded.file.sequence_path==path,"save-as retains sequence identity separately");
        auto reopened=load_document_file(saved);
        check(reopened.data.active_plane()->raster->same_pixels(*doc.data.active_plane()->raster),"ordinary TGA save reopens with exact RGBA");
        doc.undo();check(doc.modified()&&doc.data.active_plane()->raster->pixel(8,2)==red,"undo after save restores prior image and dirty");
        doc.redo();check(!doc.modified(),"redo reaches saved external revision");
        const auto before=read_file(native_path(saved));
        rejects([&]{save_document_file(doc,loaded.file,temp.filePath("no.unsupported"));},"unsupported export format rejected");
        check(read_file(native_path(saved))==before&&!doc.modified(),"failed save retains original file and revision");
        const auto blocked=temp.filePath("blocked.tga");std::filesystem::create_directory(native_path(blocked));
        doc.transact("pending",[red](DocumentData& d){d.active_plane()->raster->set_pixel(1,1,red);});
        const auto old_path=doc.path,old_sequence=native_path(loaded.file.sequence_path);
        const auto old_source=loaded.file.source_path;const auto original_ptr=doc.data.original;
        const auto generation=doc.state_generation();
        bool replace_failed=false;
        try{save_document_file(doc,loaded.file,blocked);}
        catch(const std::system_error& failure){replace_failed=std::string(failure.what()).find("Replace save target")!=std::string::npos;}
        check(replace_failed,"replacement-stage error is reported with atomic replacement context");
        check(std::filesystem::is_directory(native_path(blocked))&&doc.modified()&&doc.state_generation()==generation,
              "failed atomic replacement preserves target and pending revision");
        check(doc.path==old_path&&doc.data.original==original_ptr&&loaded.file.source_path==old_source&&native_path(loaded.file.sequence_path)==old_sequence,
              "failed atomic replacement preserves file identity and raw baseline");

        auto moving_data=make_document(8,8);moving_data.layers[0].common.flags[2]=1;moving_data.active_plane()->common.flags[2]=1;
        moving_data.active_plane()->raster->set_pixel(2,2,red);Document moving(std::move(moving_data));moving.set_region_selection(rectangle_selection({1,1,3,3},{},{8,8}));
        moving.begin_floating_selection_move("capture");moving.move_floating_selection(2,1);const auto live=moving.floating_selection();
        DocumentFileState moving_file;moving_file.extension="tga";moving_file.write_options.tga.depth=32;
        const auto moving_generation=moving.state_generation();
        rejects([&]{save_document_file(moving,moving_file,temp.filePath("floating-raw.tga"),SavePolicy::ExactRaw);},"external ExactRaw rejects live floating content");
        check(moving.floating_selection()==live&&moving.state_generation()==moving_generation,"external ExactRaw rejection preserves the untouched pending payload");
        rejects([&]{save_document_file(moving,moving_file,temp.filePath("missing-dir/floating.tga"));},"external failed destination reports its file error after settlement");
        check(!moving.has_floating_selection()&&moving.modified()&&moving_file.source_path.isEmpty(),"failed external save retains settled pixels and preserves file identity");
        moving.undo();check(moving.has_floating_selection(),"external failed-save settlement remains undoable");
        const auto moving_path=temp.filePath("floating-settled.tga");save_document_file(moving,moving_file,moving_path);
        const auto moving_reopened=load_document_file(moving_path);
        check(!moving.has_floating_selection()&&!moving.modified()&&moving_reopened.data.active_plane()->raster->pixel(4,3)==red
            &&!moving_reopened.data.active_plane()->raster->pixel(2,2).a,"external save serializes materialized floating pixels and initializes clean state");
        moving.undo();check(moving.has_floating_selection()&&moving.modified(),"external successful save retains the floating materialization undo item");

        Raster binary(17,5);binary.set_pixel(0,0,black);binary.set_pixel(8,2,red);
        Raster line(17,5);line.set_pixel(0,0,black);
        const std::vector<RetasResourceUpdate> records{{retas_resource_mainline_mask,encode_retas_nonwhite_mask(line)}};
        auto with_mask=rewrite_retas_resource_archive(encode_tga(binary,{true,32}),records);
        const auto line_path=temp.filePath("主线和色线.tga");write_file_atomic(native_path(line_path),with_mask);
        auto split=load_document_file(line_path);Document split_doc(std::move(split.data));split_doc.path=native_path(line_path);
        check(split_doc.data.layers.size()==1&&split_doc.data.layers[0].planes.size()==2,"TGA resource restores two planes");
        check(split_doc.data.layers[0].planes[1].raster->pixel(0,0)==black&&split_doc.data.layers[0].planes[0].raster->pixel(8,2)==red,"mask separates mainline from color evidence");
        split_doc.transact("recolor",[blue](DocumentData& d){d.layers[0].planes[0].raster->set_pixel(8,2,blue);d.layers[0].planes[0].pixels_changed=true;});
        const auto split_saved=temp.filePath("已上色分平面.tga");save_document_file(split_doc,split.file,split_saved);
        auto split_again=load_document_file(split_saved);
        check(split_again.data.layers[0].planes[1].raster->pixel(0,0)==black&&split_again.data.layers[0].planes[0].raster->pixel(8,2)==blue,"compatible TGA save preserves mainline identity after recolor");
        check(split_again.file.resources->find(retas_resource_mainline_mask)->payload==records[0].payload,"regenerated mainline mask stays independent of fill colors");

        const std::vector<RetasResourceUpdate> unknown{{0xffef,Bytes{1,2,3,4}}};
        auto opaque=rewrite_retas_resource_archive(encode_tga(binary),unknown);
        const auto opaque_path=temp.filePath("未知载荷.tga");write_file_atomic(native_path(opaque_path),opaque);
        auto partial=load_document_file(opaque_path);Document partial_doc(std::move(partial.data));partial_doc.path=native_path(opaque_path);
        check(partial_doc.data.has_unrendered_content(),"unknown image resource is explicit unrestored content");
        rejects([&]{save_document_file(partial_doc,partial.file,temp.filePath("不可丢弃.cel"));},"CEL conversion refuses to discard unrestored image resources");
        save_document_file(partial_doc,partial.file,temp.filePath("未知原始副本.tga"),SavePolicy::ExactRaw);
        check(read_file(native_path(temp.filePath("未知原始副本.tga")))==opaque,"unknown resources remain available through exact copy");
        for(int argument=1;argument+1<argc;argument+=2){
            const auto input=QString::fromUtf8(argv[argument]);
            const auto stem=QString::fromUtf8(argv[argument+1]);
            const auto untouched=read_file(native_path(input));
            auto production=load_document_file(input);Document production_doc(std::move(production.data));
            production_doc.path=native_path(input);
            check(!production_doc.data.has_unrendered_content(),"sample has no unrendered image resource");
            const auto expected=production_doc.data.composite();
            save_document_file(production_doc,production.file,stem+".tga");
            const auto tga_again=load_document_file(stem+".tga");
            check(tga_again.data.composite().same_pixels(expected),"production TGA semantic save/reopen");
            save_document_file(production_doc,production.file,stem+".cel");
            const auto cel_again=load_document_file(stem+".cel");
            check(cel_again.data.composite().same_pixels(expected),"production CEL semantic save/reopen");
            check(read_file(native_path(input))==untouched,"production source bytes remain unchanged");
            std::cout<<input.toStdString()<<": "<<expected.width<<'x'<<expected.height
                     <<", layers="<<production_doc.data.layers.size()<<", output="<<stem.toStdString()<<'\n';
        }
        std::cout<<checks<<" document format lifecycle checks passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
