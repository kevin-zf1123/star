#include "main_window.hpp"
#include "options/layer_move_options.hpp"
#include <QApplication>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void provider(){
    QSettings().clear();QSettings().setValue("Tool/LayerMoveTool/Target",2);
    const auto keys=QSettings().allKeys();
    paintman::LayerMoveOptions options;
    check(options.settings().target==retas::LayerMoveTarget::SelectedLayers,"target defaults to layers and ignores invented persistent keys");
    int changed{};options.changed=[&]{++changed;};
    for(int target:{1,2,0}){
        check(options.execute_option(2504).applied,"edit-target option cycles");
        check(static_cast<int>(options.settings().target)==target,"target cycles layers, Grid, Guide in native order");
    }
    check(changed==3,"each executed target change is published once");
    check(options.option_state(2502)==2&&!options.execute_option(2502).handled,"brush commands cannot mutate layer-move settings");
    auto* guide=options.findChild<QRadioButton*>("layer-move-target-2");
    check(guide,"Guide selector is present");guide->click();
    check(options.settings().target==retas::LayerMoveTarget::Guide,"radio selection uses the same target provider");
    paintman::LayerMoveOptions fresh;
    check(fresh.settings().target==retas::LayerMoveTarget::SelectedLayers&&QSettings().allKeys()==keys&&QSettings().value(keys.front()).toInt()==2,
          "new provider resets transient mode without reading or writing profile fields");
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);QCoreApplication::setOrganizationName("retas-contracts");QCoreApplication::setApplicationName("layer-move");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    try{provider();std::cout<<checks<<" layer-move UI checks passed\n";return 0;}
    catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
