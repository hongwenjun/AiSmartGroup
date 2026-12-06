//----------------------------------------------------------------------------
// OptionsDialog.h -- 参数对话框
//----------------------------------------------------------------------------
#ifndef SG_OPTIONS_DIALOG_H
#define SG_OPTIONS_DIALOG_H

#include "Plugin.h"

// 弹出参数对话框。用户点“确定”返回 true 并更新 opt；取消返回 false。
bool SGShowOptionsDialog(SGOptions& opt);

#endif // SG_OPTIONS_DIALOG_H
