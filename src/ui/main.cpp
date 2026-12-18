#include "main_window.hpp"
#include "theme.hpp"
#include "preference_settings.hpp"
#include "retas/application_preferences.hpp"
#include "retas/byte_storage.hpp"
#include "platform_paths.hpp"
#include <QApplication>
#include <QStandardPaths>
#include <QMessageBox>
#include <QLibraryInfo>
#include <QTimer>
#include <QTranslator>
int main(int argc,char** argv){
    QApplication app(argc,argv);
    QApplication::setOrganizationName("RETASRebuild");
    QApplication::setApplicationName("PaintMan");
    QApplication::setApplicationVersion("0.1.0");
    paintman::apply_theme(app);
    QTranslator qt_chinese;
    if(qt_chinese.load("qtbase_zh_CN",QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&qt_chinese);
    try{
    const auto preference_root=qEnvironmentVariable("PAINTMAN_PREFERENCE_ROOT",QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)+"/Preference");
    bool valid{};const auto cp=qEnvironmentVariable("PAINTMAN_PREFERENCE_CODE_PAGE","65001").toUInt(&valid);
    if(!valid)throw std::invalid_argument("Invalid PAINTMAN_PREFERENCE_CODE_PAGE");
    paintman::configure_native_preferences(paintman::native_path(preference_root),{cp});
    paintman::PreferenceSettings preferences;
    const auto [total,available]=retas::physical_memory_status();retas::ByteStoragePolicy storage;storage.enabled=true;storage.resident_limit=retas::native_vm_memory_budget(preferences.value("PrefInfo/VMAllocateProcess",0).toInt(),preferences.value("PrefInfo/VMAllocatePercent",50).toInt(),total,available);
    if(preferences.value("PrefInfo/VMFolderSetting",0).toInt()){const auto folder=paintman::native_path(preferences.value("PrefInfo/VMFolderPath").toString());if(std::filesystem::is_directory(folder))storage.directory=folder;}
    retas::configure_byte_storage(std::move(storage));
    int result{};
    {
    paintman::MainWindow window;window.show();
    const auto paths=QApplication::arguments().mid(1);
    QTimer::singleShot(0,&window,[&window,paths]{for(const auto& path:paths)window.open_file(path);});
    result=app.exec();
    }
    paintman::flush_native_preferences();return result;
    }catch(const std::exception& e){QMessageBox::critical(nullptr,"PaintMan",QString::fromUtf8(e.what()));return 1;}
}
