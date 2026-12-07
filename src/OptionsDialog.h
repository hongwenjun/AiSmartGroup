//----------------------------------------------------------------------------
// OptionsDialog.h -- 参数对话框
//----------------------------------------------------------------------------
#ifndef SG_OPTIONS_DIALOG_H
#define SG_OPTIONS_DIALOG_H

#include "Plugin.h"

// 弹出参数对话框。用户点“确定”返回 true 并更新 opt；取消返回 false。
bool SGShowOptionsDialog(SGOptions& opt);

// 多图层确认框（v1.2.3）。
//   message : 正文（含图层数量、目标图层名、后果说明）
//   dontAsk : 用户是否勾了“不再询问”
//   返回    : 1 = 合并到最上层后分组，2 = 按图层分别分组，0 = 取消（什么都不做）
int SGAskMultiLayerMerge(const wchar_t* message, bool* dontAsk);

#endif // SG_OPTIONS_DIALOG_H
