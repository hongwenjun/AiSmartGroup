//----------------------------------------------------------------------------
// sdkstub/IllustratorSDK.h
//
// ⚠️ 这不是 Adobe 的 SDK！只是把这个项目用到的 AI SDK 接口声明出来，
//    好在没有安装 Illustrator SDK 的机器上做一遍语法检查：
//
//      g++ -std=c++17 -fsyntax-only -I test/sdkstub -I src src/*.cpp
//
//    真正编译插件必须用官方 SDK 头文件（$(AISDK)\source）。
//----------------------------------------------------------------------------
#ifndef SG_SDK_STUB_H
#define SG_SDK_STUB_H

#include <windows.h>
#include <cstring>
#include <string>

#define ASAPI
#define AIAPI
#define kNoErr 0

typedef int32_t    ASErr;
typedef int32_t    SPErr;
typedef int32_t    AIErr;
typedef int32_t    AIBoolean;
typedef double     AIReal;
typedef void*      SPPluginRef;

namespace ai {
typedef int16_t int16;
typedef int32_t int32;
typedef double  real;

class UnicodeString {
public:
    UnicodeString() {}
    explicit UnicodeString(const char*) {}
    UnicodeString& operator=(const UnicodeString&) { return *this; }
};
} // namespace ai

struct SPBasicSuite;

struct SPMessageData { SPPluginRef self; SPBasicSuite* basic; };

struct SPInterfaceMessage { SPMessageData d; };

struct SPBasicSuite {
    SPErr AcquireSuite(const char*, ai::int32, const void**);
    SPErr ReleaseSuite(const char*, ai::int32);
};

//----------------------------- 图稿 ----------------------------------------
struct ArtObject;
typedef ArtObject*  AIArtHandle;
typedef void*       AIArtSet;
typedef void*       AILayerHandle;

struct AIRealRect  { AIReal left, top, right, bottom; };
struct AIRealPoint { AIReal h, v; };

struct AIPathSegment {
    AIRealPoint p, in, out;
    AIBoolean   corner;
};

struct AIColor { int kind; };
struct AIPaintStyle { AIColor color; AIReal width; };
struct AIPathStyle {
    AIBoolean    fillPaint;
    AIBoolean    strokePaint;
    AIPaintStyle fill;
    AIPaintStyle stroke;
};

enum {
    kGroupArt = 1,
    kPathArt  = 2,
};

enum {
    kPlaceInsideOnTop    = 0,
    kPlaceInsideOnBottom = 1,
    kPlaceAbove          = 2,
    kPlaceBelow          = 3,
    kPlaceAboveAll       = 6,
    kPlaceBelowAll       = 7,
};

enum {
    kArtSelected = 0x0001,
    kArtLocked   = 0x0002,
    kArtHidden   = 0x0004,
};

struct AIArtSuite {
    AIErr GetArtParent(AIArtHandle, AIArtHandle*);
    AIErr GetArtBounds(AIArtHandle, AIRealRect*);
    AIErr NewArt(ai::int16, ai::int16, AIArtHandle, AIArtHandle*);
    AIErr ReorderArt(AIArtHandle, ai::int16, AIArtHandle);
    AIErr SetArtUserAttr(AIArtHandle, ai::int32, ai::int32);
    AIErr GetLayerOfArt(AIArtHandle, AILayerHandle*);
    AIErr DisposeArt(AIArtHandle);
};

struct AIArtSetSuite {
    AIErr NewArtSet(AIArtSet*);
    AIErr SelectedArtSet(AIArtSet);
    AIErr CountArtSet(AIArtSet, size_t*);
    AIErr IndexArtSet(AIArtSet, size_t, AIArtHandle*);
    AIErr DisposeArtSet(AIArtSet*);
};

//----------------------------- 菜单 ----------------------------------------
typedef void* AIMenuItemHandle;
typedef void* AIMenuGroup;
typedef ai::int32 AIMenuItemOption;

struct AIPlatformAddMenuItemDataUS {
    const char*       groupName;
    ai::UnicodeString itemText;
};

struct AIMenuMessage {
    SPMessageData   d;
    AIMenuItemHandle menuItem;
};

enum {
    kMenuItemNoOptions   = 0,
    kMenuItemIsSeparator = (1 << 2),
    kMenuGroupNoOptions  = 0,
};

struct AIMenuSuite {
    AIErr AddMenuItem(SPPluginRef, const char*, AIPlatformAddMenuItemDataUS*,
                      AIMenuItemOption, AIMenuItemHandle*);
    AIErr AddMenuGroupAsSubMenu(const char*, ai::int32, AIMenuItemHandle, AIMenuGroup*);
};

//----------------------------- 其它 ----------------------------------------
struct AIUndoSuite {
    AIErr SetUndoTextUS(const ai::UnicodeString&, const ai::UnicodeString&);
};

struct AIDocumentSuite {
    AIErr SyncDocument();
    AIErr RedrawDocument();
};

struct AIPathSuite {
    AIErr SetPathSegmentCount(AIArtHandle, ai::int32);
    AIErr SetPathSegments(AIArtHandle, ai::int32, ai::int32, AIPathSegment*);
    AIErr SetPathClosed(AIArtHandle, AIBoolean);
};

struct AIPathStyleSuite {
    AIErr GetCurrentPathStyle(AIPathStyle*);
    AIErr SetPathStyle(AIArtHandle, AIPathStyle*);
};

//----------------------------- 常量 ----------------------------------------
#define kSPInterfaceCaller           "SP Interface"
#define kSPInterfaceStartupSelector  "Startup"
#define kSPInterfaceShutdownSelector "Shutdown"
#define kCallerAIMenu                "AI Menu"
#define kSelectorAIGoMenuItem        "AI Go"
#define kCallerAINotify              "AI Notifier"

#define kAIArtSuite            "AI Art Suite"
#define kAIArtSuiteVersion     1
#define kAIArtSetSuite         "AI Art Set Suite"
#define kAIArtSetSuiteVersion  1
#define kAIMenuSuite           "AI Menu Suite"
#define kAIMenuSuiteVersion    1
#define kAIUndoSuite           "AI Undo Suite"
#define kAIUndoSuiteVersion    1
#define kAIDocumentSuite       "AI Document Suite"
#define kAIDocumentSuiteVersion 1
#define kAIPathSuite           "AI Path Suite"
#define kAIPathSuiteVersion    1
#define kAIPathStyleSuite      "AI Path Style Suite"
#define kAIPathStyleSuiteVersion 1

#define kOtherPalettesMenuGroup "Other Palettes Menu Group"

// MSVC 专有的 CRT 函数，给 MinGW 语法检查用
#ifndef _TRUNCATE
#define _TRUNCATE ((size_t)-1)
#endif
#define _vsnwprintf_s(buf, cnt, trunc, fmt, ...) \
    vswprintf((buf), (cnt), (fmt), __VA_ARGS__)
#define swprintf_s(buf, ...) swprintf((buf), _countof(buf), __VA_ARGS__)

#endif // SG_SDK_STUB_H
