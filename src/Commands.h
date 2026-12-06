//----------------------------------------------------------------------------
// Commands.h -- 菜单命令入口
//----------------------------------------------------------------------------
#ifndef SG_COMMANDS_H
#define SG_COMMANDS_H

#include "IllustratorSDK.h"

// 智能群组：showDialog = true 时先弹参数对话框
ASErr SGCmdSmartGroup(bool showDialog);

// 预览容差框：把每个对象扩张后的外框画成辅助图形（对应 CDR 版 BBox_DrawRectangle）
ASErr SGCmdPreviewBoxes();

// 关于
ASErr SGCmdAbout();

// 诊断：把套件状态、文档/选择情况、日志路径一次性列出来（排查“点了没反应”）
ASErr SGCmdDiagnostics();

#endif // SG_COMMANDS_H
