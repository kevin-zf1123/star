#include "main_window.hpp"
#include "dialogs/color_chart_editor.hpp"
#include "platform_paths.hpp"
#include "retas/color_chart.hpp"
#include <QAction>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QMenu>
#include "preference_settings.hpp"

namespace paintman {
void MainWindow::refresh_recent_files(){
    for(int i=0;i<recent_files_.paths().size();++i)if(!actions_.contains(QString("FILE_RECENT_%1").arg(i)))recent_files_menu_->addAction(action(QString("FILE_RECENT_%1").arg(i),QString()));
    for(int i=0;actions_.contains(QString("FILE_RECENT_%1").arg(i));++i)if(auto* item=actions_.value(QString("FILE_RECENT_%1").arg(i))){
        const bool present=i<recent_files_.paths().size();item->setVisible(present);item->setEnabled(present);
        if(!present&&i==0){item->setVisible(true);item->setEnabled(false);item->setText("项目不存在");}
        if(present){const auto& path=recent_files_.paths()[i];item->setText(QString("&%1 %2").arg(i+1).arg(QString(path).replace('&',"&&")));item->setData(path);item->setToolTip(path);}else item->setData({});
    }
}
void MainWindow::touch_recent_file(const QString& path){recent_files_.touch(path);refresh_recent_files();}
void MainWindow::edit_close_save_policy(){
    PreferenceSettings settings;const auto initial=close_save_policy(settings);
    QDialog dialog(this);dialog.setObjectName("close-save-policy");dialog.setWindowTitle("关闭时保存设置");QFormLayout layout(&dialog);
    QCheckBox cel("关闭最后一个窗口时保存已有画稿"),score("关闭最后一个窗口时保存已有摄影表"),chart("关闭最后一个窗口时保存已有色指定表");
    cel.setObjectName("auto-save-cel");score.setObjectName("auto-save-score");chart.setObjectName("auto-save-chart");
    cel.setChecked(initial.cel!=0);score.setChecked(initial.score!=0);chart.setChecked(initial.chart!=0);
    for(auto* box:{&cel,&score,&chart})layout.addRow(box);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()==QDialog::Accepted){settings.setValue("PrefInfo/AutoSaveCel",int(cel.isChecked()));settings.setValue("PrefInfo/AutoSaveScore",int(score.isChecked()));settings.setValue("PrefInfo/AutoSaveChart",int(chart.isChecked()));}
}
bool MainWindow::confirm_close_chart(ColorChartEditor* editor){
    if(!editor)return true;
    const QPointer<MainWindow> alive(this);const QPointer<ColorChartEditor> target(editor);const auto document=editor->document();
    if(!document->modified())return true;
    const auto path=document->path;const auto generation=document->state_generation();
    const auto valid=[&]{return alive&&target&&target->document()==document&&document->path==path&&document->state_generation()==generation;};
    const bool eligible=!path.empty()&&QFileInfo::exists(ui_path(path));PreferenceSettings settings;
    if(close_save_policy(settings).decide(retas::FileDocumentKind::Chart,true,true,eligible)==retas::CloseSaveDecision::Save)
        return save_chart(editor)&&alive&&target&&target->document()==document&&!document->modified();
    const auto response=QMessageBox::question(this,"保存更改","关闭前保存当前色指定表的更改？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
    if(!valid()||response==QMessageBox::Cancel)return false;
    return response!=QMessageBox::Save||(save_chart(editor)&&alive&&target&&target->document()==document&&!document->modified());
}
}
