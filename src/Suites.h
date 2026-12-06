//----------------------------------------------------------------------------
// Suites.h -- Illustrator 套件（suite）指针声明
//
// Illustrator 的 API 全部通过 suite 指针访问，插件启动时 Acquire，
// 关闭时 Release。每个 suite 必须在这里 extern、在 Suites.cpp 里定义一次。
//----------------------------------------------------------------------------
#ifndef SG_SUITES_H
#define SG_SUITES_H

#include "IllustratorSDK.h"

extern "C" {
    extern SPBasicSuite*     sSPBasic;      // 基础套件：AcquireSuite / 内存分配
    extern AIArtSuite*       sAIArt;        // 图稿：取外框、建组、改层级
    extern AIArtSetSuite*    sAIArtSet;     // 图稿集合：取当前选择
    extern AIMenuSuite*      sAIMenu;       // 菜单
    extern AIUndoSuite*      sAIUndo;       // 撤销事务文本
    extern AIDocumentSuite*  sAIDocument;   // 文档：同步/重绘
    extern AIPathSuite*      sAIPath;       // 路径：画预览框
    extern AIPathStyleSuite* sAIPathStyle;  // 路径外观：预览框的描边
}

ASErr SGAcquireSuites(SPBasicSuite* basic);
void  SGReleaseSuites();

#endif // SG_SUITES_H
