//----------------------------------------------------------------------------
// Suites.h -- Illustrator 套件（suite）指针声明
//
// Illustrator 的 API 全部通过 suite 指针访问，插件启动时 Acquire，
// 关闭时 Release。每个 suite 必须在这里 extern、在 Suites.cpp 里定义一次。
//----------------------------------------------------------------------------
#ifndef SG_SUITES_H
#define SG_SUITES_H

#include "IllustratorSDK.h"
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
    extern AIPathSuite*      sAIPath;       // 路径：画预览框
    extern AIPathStyleSuite* sAIPathStyle;  // 路径外观：预览框的描边
    extern AILayerSuite*     sAILayer;      // 图层：诊断信息用
}

ASErr SGAcquireSuites(SPBasicSuite* basic);
void  SGReleaseSuites();

// 核心套件是否齐全（自检/诊断用）：缺了就别干活，否则必崩
bool  SGCoreSuitesReady();

// 可选套件补拿：有些套件在 kSPInterfaceStartupSelector 阶段还没注册
// （实测 kAIPathSuite 在启动时拿到 NULL），命令执行时再试一次。
void  SGEnsureOptionalSuites();

#endif // SG_SUITES_H
