//----------------------------------------------------------------------------
// Suites.h -- Illustrator 套件（suite）指针声明
//
// Illustrator 的 API 全部通过 suite 指针访问，插件启动时 Acquire，
// 关闭时 Release。每个 suite 必须在这里 extern、在 Suites.cpp 里定义一次。
//----------------------------------------------------------------------------
#ifndef SG_SUITES_H
#define SG_SUITES_H

#include "IllustratorSDK.h"
// 面板 / 主题 / 通知器 / 应用上下文这几个套件不在 IllustratorSDK.h 的总头里，
// 要单独 include
#include "AIPanel.h"
#include "AIUITheme.h"
#include "AINotifier.h"
#include "AIContext.h"
// ai::UnicodeString 的实现由 SDK 以源码形式提供（IAIUnicodeString.cpp），
// 但它内部要通过 sAIUnicodeString 套件指针转发，所以必须先拿到这个套件。
#include "AIUnicodeString.h"

extern "C" {
    extern SPBasicSuite*     sSPBasic;      // 基础套件：AcquireSuite / 内存分配
    extern SPBlocksSuite*    sSPBlocks;     // 内存块：SDK 里的 ai::AutoBuffer 依赖
    extern AIUnicodeStringSuite* sAIUnicodeString;  // 字符串：ai::UnicodeString 的实现依赖
    extern AIArtSuite*       sAIArt;        // 图稿：取外框、建组、改层级
    extern AIArtSetSuite*    sAIArtSet;     // 图稿集合：取当前选择、按图层枚举
    extern AIMenuSuite*      sAIMenu;       // 菜单
    extern AIUndoSuite*      sAIUndo;       // 撤销事务文本
    extern AIDocumentSuite*  sAIDocument;   // 文档：同步/重绘
    extern AIPathSuite*      sAIPath;       // 路径：备用（读路径段由 Art 套件完成）
    extern AIPathStyleSuite* sAIPathStyle;  // 路径外观：备用
    extern AILayerSuite*     sAILayer;      // 图层：备用
    // 应用上下文：建立“当前文档 / 当前视图 / 一个可撤销操作”的作用域。
    // 面板按钮是操作系统直接调过来的，那时 AI 没有建立上下文，必须自己 Push。
    extern AIAppContextSuite* sAIAppContext;
    extern AIPanelSuite*     sAIPanel;      // 面板：AI 原生浮动面板
    extern AIPanelFlyoutMenuSuite* sAIPanelFlyoutMenu;  // 面板右上角的弹出菜单
    extern AIUIThemeSuite*   sAIUITheme;    // 主题配色：面板跟着 AI 的深浅色走
    extern AINotifierSuite*  sAINotifier;   // 通知：主题变化重绘、退出时销毁面板
}

ASErr SGAcquireSuites(SPBasicSuite* basic);
void  SGReleaseSuites();

// 核心套件是否齐全（自检/诊断用）：缺了就别干活，否则必崩
bool  SGCoreSuitesReady();

// 可选套件补拿：有些套件在 kSPInterfaceStartupSelector 阶段还没注册
// （实测 kAIPathSuite 在启动时拿到 NULL），命令执行时再试一次。
void  SGEnsureOptionalSuites();

#endif // SG_SUITES_H
