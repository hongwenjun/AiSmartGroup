//----------------------------------------------------------------------------
// Suites.cpp -- 套件指针定义与获取/释放
//----------------------------------------------------------------------------
#include "Suites.h"

extern "C" {
    SPBasicSuite*     sSPBasic     = nullptr;
    AIArtSuite*       sAIArt       = nullptr;
    AIArtSetSuite*    sAIArtSet    = nullptr;
    AIMenuSuite*      sAIMenu      = nullptr;
    AIUndoSuite*      sAIUndo      = nullptr;
    AIDocumentSuite*  sAIDocument  = nullptr;
    AIPathSuite*      sAIPath      = nullptr;
    AIPathStyleSuite* sAIPathStyle = nullptr;
}

#define SG_ACQUIRE(name, ver, ptr)                                          \
    do {                                                                    \
        const SPErr _e = sSPBasic->AcquireSuite((name), (ver),               \
                                                (const void**)&(ptr));       \
        if (_e != kNoErr) { (ptr) = nullptr; return (ASErr)_e; }             \
    } while (0)

ASErr SGAcquireSuites(SPBasicSuite* basic)
{
    if (!basic) return kNoErr;
    sSPBasic = basic;

    SG_ACQUIRE(kAIArtSuite,       kAIArtSuiteVersion,       sAIArt);
    SG_ACQUIRE(kAIArtSetSuite,    kAIArtSetSuiteVersion,    sAIArtSet);
    SG_ACQUIRE(kAIMenuSuite,      kAIMenuSuiteVersion,      sAIMenu);
    SG_ACQUIRE(kAIUndoSuite,      kAIUndoSuiteVersion,      sAIUndo);
    SG_ACQUIRE(kAIDocumentSuite,  kAIDocumentSuiteVersion,  sAIDocument);
    SG_ACQUIRE(kAIPathSuite,      kAIPathSuiteVersion,      sAIPath);
    SG_ACQUIRE(kAIPathStyleSuite, kAIPathStyleSuiteVersion, sAIPathStyle);

    return kNoErr;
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
    SG_RELEASE(kAIPathStyleSuite, kAIPathStyleSuiteVersion, sAIPathStyle);
    SG_RELEASE(kAIPathSuite,      kAIPathSuiteVersion,      sAIPath);
    SG_RELEASE(kAIDocumentSuite,  kAIDocumentSuiteVersion,  sAIDocument);
    SG_RELEASE(kAIUndoSuite,      kAIUndoSuiteVersion,      sAIUndo);
    SG_RELEASE(kAIMenuSuite,      kAIMenuSuiteVersion,      sAIMenu);
    SG_RELEASE(kAIArtSetSuite,    kAIArtSetSuiteVersion,    sAIArtSet);
    SG_RELEASE(kAIArtSuite,       kAIArtSuiteVersion,       sAIArt);
    sSPBasic = nullptr;
}
