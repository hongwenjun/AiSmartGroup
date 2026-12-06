//----------------------------------------------------------------------------
// Commands.h -- 菜单命令入口
//----------------------------------------------------------------------------
#ifndef SG_COMMANDS_H
#define SG_COMMANDS_H

#include "IllustratorSDK.h"

#include <string>

// 智能群组：showDialog = true 时先弹参数对话框
ASErr SGCmdSmartGroup(bool showDialog);

// 面板里调用：跑一遍智能群组，结果摘要写进 summary（不弹统计框）。
// summary == nullptr 时等同于 SGCmdSmartGroup()。
ASErr SGRunSmartGroup(bool showDialog, std::wstring* summary);

// 关于
ASErr SGCmdAbout();

#endif // SG_COMMANDS_H
