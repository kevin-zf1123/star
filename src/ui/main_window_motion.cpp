#include "io/svd_import_settings.hpp"
#include "main_window.hpp"
#include "cut_folder_preferences.hpp"
#include "dialogs/motion_dialog.hpp"
#include "preference_settings.hpp"
#include "platform_paths.hpp"
#include "panels/sequence_panel.hpp"
#include "dialogs/score_editor.hpp"
#include "retas/score_motion_check.hpp"
#include "retas/score_sound_playback.hpp"
#include "retas/legacy_text.hpp"
#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
namespace paintman {
void MainWindow::show_motion_check(bool settings_only){
    const QPointer<MainWindow> alive(this);
    if(settings_only){edit_motion_preferences(this);return;}
    const auto settings=motion_preferences();QPointer<MotionDialog> dialog;const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});
    if(auto* editor=active_score()){
        const auto document=editor->document();if(!settle_score_views(document)||!alive)return;
        const auto closes=native_owner_closes_;closes->flush();const auto close_on_exit=qScopeGuard([closes]{try{closes->flush();}catch(...){}});auto workflow=std::make_shared<retas::ScoreWorkflow>(*document,cut_folder_load_settings());closes->add([workflow]{workflow->close();});workflow->refresh_cut_folder();if(!workflow->cut_folder())throw std::invalid_argument("摄影表动检需要关联的镜头文件夹："+workflow->association_error());
        auto audio=retas::make_score_motion_audio(retas::global_score_sound_player(),document->sound_binding());
        auto player=std::make_shared<retas::ScoreMotionCheckSession>(*document,*workflow->cut_folder(),settings,retas::ScoreMotionRange{},retas::default_batch_image_codecs(svd_import_settings()),std::move(audio));
        dialog=new MotionDialog([player](auto time,auto commands){const auto e=player->tick(time,commands);return MotionDisplayFrame{e.frame,e.blank,e.exited,e.playing,QString("摄影表 · %1 · %2 fps  %3").arg(e.frame_index+1).arg(e.fps).arg(QString::fromStdString(retas::decode_cp936(e.voice)))};},[player]{(void)player->close();},settings.blank_color,this,settings.scale);closes->flush();
    }else{
        const QPointer<Canvas> canvas=active_canvas();const auto document=settle_active_edit(canvas);if(!document||!alive||!canvas)return;
        const auto path=ui_path(document->path);auto files=sequence_->paths();int index=files.indexOf(path);
        if(index<0){files=sequence_image_paths(QFileInfo(path).absolutePath());index=files.indexOf(path);}
        if(files.size()<2||index<0)throw std::invalid_argument("画稿动检需要当前画稿所在序列中至少两张图像。");
        std::vector<std::filesystem::path> paths;for(const auto& file:files)paths.push_back(native_path(file));
        retas::CelSequenceProviders providers;providers.load=[](const auto& path,std::stop_token stop)->std::optional<retas::BatchDecodedImage>{if(stop.stop_requested())throw std::runtime_error("动检已取消");try{auto loaded=load_document_file(ui_path(path));return retas::BatchDecodedImage{std::move(loaded.data),{std::move(loaded.file.resources),{}}};}catch(const retas::FormatError&){return {};}};
        auto sequence=std::make_shared<retas::CelSequence>(std::move(paths),std::size_t(index),retas::BatchDecodedImage{document->data,{}},std::move(providers));sequence->document().set_region_selection(document->region_selection);
        retas::MotionFrameRequest request;request.settings=settings;request.text_fonts=retas::MotionTextFonts::Qt;if(settings.show_light_table)request.light_table=canvas->motion_light_table();
        auto player=std::make_shared<retas::MotionCheckSession>(*sequence,std::move(request));
        dialog=new MotionDialog([sequence,player](auto time,auto commands){const auto e=player->tick(time,commands);return MotionDisplayFrame{e.frame,e.blank,e.exited,e.playing,QString("画稿 · %1 / %2").arg(e.index+1).arg(sequence->paths().size())};},[sequence,player]{save_motion_preferences(player->settings());(void)player->close();},settings.blank_color,this,settings.scale);
    }
    dialog->place_on_preferred_monitor();dialog->exec();
}
}
