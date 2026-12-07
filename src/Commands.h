//----------------------------------------------------------------------------
// Commands.h -- 命令入口（全部由面板调用；菜单里只剩“群组面板”一项）
//----------------------------------------------------------------------------
#ifndef SG_COMMANDS_H
#define SG_COMMANDS_H

#include "IllustratorSDK.h"

#include <string>

// 面板里调用：跑一遍智能群组，结果摘要写进 summary（不弹统计框）。
// showDialog = true 时先弹参数对话框（目前面板走 false）。
ASErr SGRunSmartGroup(bool showDialog, std::wstring* summary);

// 关于（面板右上角菜单里调用）
ASErr SGCmdAbout();

#endif // SG_COMMANDS_H
