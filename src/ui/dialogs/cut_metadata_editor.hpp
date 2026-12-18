#pragma once
#include "retas/cut_folder_root.hpp"
class QWidget;
namespace paintman {
enum class CutEdit { Information, Progress, Check, Direction };
bool edit_cut_metadata(QWidget*,retas::CutFolderRoot&,const retas::CutFolderRootLoadSettings&,CutEdit);
}
