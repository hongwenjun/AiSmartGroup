//----------------------------------------------------------------------------
// Panel.h -- Illustrator 原生浮动面板
//
// 用 SDK 的 AIPanelSuite 建的“真面板”：
//   · 面板外框、标题栏、折叠、停靠、关闭按钮都由 Illustrator 自己画，
//     所以它跟 2023 的原生面板完全一致（深色主题下也是深色）；
//   · 我们只负责内容区：SDK 给我们一个平台窗口（HWND），
//     内容区是我们自己的子窗口（见 PanelUI.cpp）。
//----------------------------------------------------------------------------
#ifndef SG_PANEL_H
#define SG_PANEL_H

#include "IllustratorSDK.h"

// 创建并显示（幂等：已经建过就只是显示出来）
bool SGPanelCreate();

// 显示/隐藏切换（菜单“群组面板”）
void SGPanelToggle();

// 销毁面板和弹出菜单（退出时调用）
void SGPanelDestroy();

// 参数或主题变化后刷新内容区
void SGPanelRefresh();

// 把 gOptions 同步到面板控件上
void SGPanelSyncOptions();

// 状态区写一行字（支持 printf 风格）
void SGPanelSetStatusf(const wchar_t* fmt, ...);

// 面板是否已经建好
bool SGPanelExists();

#endif // SG_PANEL_H
