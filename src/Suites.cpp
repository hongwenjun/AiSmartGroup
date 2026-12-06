//----------------------------------------------------------------------------
// Suites.cpp -- 套件指针定义与获取/释放
//----------------------------------------------------------------------------
#include "Suites.h"

extern "C" {
    SPBasicSuite*     sSPBasic     = nullptr;
    SPBlocksSuite*    sSPBlocks    = nullptr;
    AIUnicodeStringSuite* sAIUnicodeString = nullptr;
    AIArtSuite*       sAIArt       = nullptr;
    AIArtSetSuite*    sAIArtSet    = nullptr;
    AIMenuSuite*      sAIMenu      = nullptr;
    AIUndoSuite*      sAIUndo      = nullptr;
    AIDocumentSuite*  sAIDocument  = nullptr;
    AIPathSuite*      sAIPath      = nullptr;
    AIPathStyleSuite* sAIPathStyle = nullptr;
    AILayerSuite*     sAILayer     = nullptr;
}

#define SG_ACQUIRE(name, ver, ptr)                                          \
    do {                                                                    \
        const SPErr _e = sSPBasic->AcquireSuite((name), (ver),               \
                                                (const void**)&(ptr));       \
        if (_e != kNoErr) { (ptr) = nullptr; return (ASErr)_e; }             \
    } while (0)

// 可选套件：拿不到不算失败（例如预览框用的 Path/PathStyle、统计用的 Undo），
// 相关功能自己判空跳过。避免某个套件版本对不上就让整个插件启动失败。
#define SG_ACQUIRE_SOFT(name, ver, ptr)                                     \
    do {                                                                    \
        if (sSPBasic->AcquireSuite((name), (ver),                            \
                                   (const void**)&(ptr)) != kNoErr)          \
            (ptr) = nullptr;                                                 \
    } while (0)

ASErr SGAcquireSuites(SPBasicSuite* basic)
{
    if (!basic) return kNoErr;
    sSPBasic = basic;

    // 必须先拿这两个基础件：ai::UnicodeString 的实现走 ai::AutoBuffer，
    // 而 AutoBuffer 的分配器要 sSPBlocks；顺序错了启动即崩溃。
    SG_ACQUIRE(kSPBlocksSuite, kSPBlocksSuiteVersion, sSPBlocks);
    SG_ACQUIRE(kAIUnicodeStringSuite, kAIUnicodeStringSuiteVersion, sAIUnicodeString);
    SG_ACQUIRE(kAIArtSuite,       kAIArtSuiteVersion,       sAIArt);
    SG_ACQUIRE(kAIArtSetSuite,    kAIArtSetSuiteVersion,    sAIArtSet);
    SG_ACQUIRE(kAIMenuSuite,      kAIMenuSuiteVersion,      sAIMenu);

    SG_ACQUIRE_SOFT(kAIUndoSuite,      kAIUndoSuiteVersion,      sAIUndo);
    SG_ACQUIRE_SOFT(kAIDocumentSuite,  kAIDocumentSuiteVersion,  sAIDocument);
    SG_ACQUIRE_SOFT(kAIPathSuite,      kAIPathSuiteVersion,      sAIPath);
    SG_ACQUIRE_SOFT(kAIPathStyleSuite, kAIPathStyleSuiteVersion, sAIPathStyle);
    SG_ACQUIRE_SOFT(kAILayerSuite,     kAILayerSuiteVersion,     sAILayer);

    return kNoErr;
}

bool SGCoreSuitesReady()
{
    return sSPBasic && sSPBlocks && sAIUnicodeString &&
           sAIArt && sAIArtSet && sAIMenu;
}

// 启动阶段有些套件还没注册（实测 AIPath 就是 NULL），命令里再补拿一次。
void SGEnsureOptionalSuites()
{
    if (!sSPBasic) return;

    if (!sAIUndo)
        SG_ACQUIRE_SOFT(kAIUndoSuite, kAIUndoSuiteVersion, sAIUndo);
    if (!sAIDocument)
        SG_ACQUIRE_SOFT(kAIDocumentSuite, kAIDocumentSuiteVersion, sAIDocument);
    if (!sAIPath)
        SG_ACQUIRE_SOFT(kAIPathSuite, kAIPathSuiteVersion, sAIPath);
    if (!sAIPathStyle)
        SG_ACQUIRE_SOFT(kAIPathStyleSuite, kAIPathStyleSuiteVersion, sAIPathStyle);
    if (!sAILayer)
        SG_ACQUIRE_SOFT(kAILayerSuite, kAILayerSuiteVersion, sAILayer);
}

#define SG_RELEASE(name, ver, ptr)     \
    do {                               \
        if (sSPBasic && (ptr)) {        \
            sSPBasic->ReleaseSuite((name), (ver)); \
            (ptr) = nullptr;           \
        }                              \
    } while (0)

void SGReleaseSuites()
{
    SG_RELEASE(kAILayerSuite,     kAILayerSuiteVersion,     sAILayer);
    SG_RELEASE(kAIPathStyleSuite, kAIPathStyleSuiteVersion, sAIPathStyle);
    SG_RELEASE(kAIPathSuite,      kAIPathSuiteVersion,      sAIPath);
    SG_RELEASE(kAIDocumentSuite,  kAIDocumentSuiteVersion,  sAIDocument);
    SG_RELEASE(kAIUndoSuite,      kAIUndoSuiteVersion,      sAIUndo);
    SG_RELEASE(kAIMenuSuite,      kAIMenuSuiteVersion,      sAIMenu);
    SG_RELEASE(kAIArtSetSuite,    kAIArtSetSuiteVersion,    sAIArtSet);
    SG_RELEASE(kAIArtSuite,       kAIArtSuiteVersion,       sAIArt);
    SG_RELEASE(kAIUnicodeStringSuite, kAIUnicodeStringSuiteVersion, sAIUnicodeString);
    SG_RELEASE(kSPBlocksSuite,    kSPBlocksSuiteVersion,    sSPBlocks);
    sSPBasic = nullptr;
}
