//----------------------------------------------------------------------------
// Plugin.h -- 插件公共声明
//----------------------------------------------------------------------------
#ifndef SG_PLUGIN_H
#define SG_PLUGIN_H

// 注意：SPConfig.h 用 defined(WIN_ENV) / defined(MAC_ENV) 判断平台，
// 所以只能定义 WIN_ENV，绝对不能定义 MAC_ENV=0（定义了就当成 Mac 直接 #error）。
#if !defined(WIN_ENV)
#define WIN_ENV 1
#endif

#include "IllustratorSDK.h"

#include <windows.h>

#include <string>
#include <vector>

//------------------------------ 基本信息 -----------------------------------
#define SG_PLUGIN_NAME        "AI Smart Group"
#define SG_PLUGIN_VERSION     "1.0.4"
#define SG_PLUGIN_VERSION_W   L"1.0.4"

// 子菜单的内部名（唯一即可，不要和别的插件重复）
#define SG_MENU_GROUP_NAME    "AI Smart Group Group"
// 子菜单显示名
#define SG_MENU_GROUP_TITLE   "智能群组"

// 资源 ID（与 res/resource.h 保持一致）
#define SG_IDD_OPTIONS        101

//------------------------------ 全局对象 -----------------------------------
extern SPPluginRef       gPluginRef;     // 本插件引用
extern HINSTANCE         gInstance;      // DLL 模块句柄（对话框要用）

extern AIMenuItemHandle  gMenuSmartGroup;   // 智能群组…（带参数对话框）
extern AIMenuItemHandle  gMenuRepeat;       // 按上次容差再群组
extern AIMenuItemHandle  gMenuPreview;      // 预览容差框
extern AIMenuItemHandle  gMenuAbout;        // 关于
extern AIMenuItemHandle  gMenuDiag;         // 诊断信息

//------------------------------ 参数 ---------------------------------------
struct SGOptions {
    // 默认给 1mm：实测 0 容差时“看起来挨着”的对象其实并不重叠，
    // 用户会误以为插件没反应。0 依然可以在对话框里手动输入。
    double tolerance    = 1.0;    // 容差（单位见 unit），正=外扩，负=内缩
    int    unit         = 0;      // 0 = 毫米(mm)，1 = 磅(pt)
    bool   sameLayer    = true;   // 只在同一图层内群组（AI 的群组不能跨图层）
    bool   selectResult = true;   // 完成后选中结果
    bool   showReport   = true;   // 完成后显示统计

    // 换算成 pt —— Illustrator 内部所有坐标都是 pt（1pt = 1/72 英寸）
    double ToleranceInPoints() const
    {
        return (unit == 0) ? tolerance * 72.0 / 25.4 : tolerance;
    }
};

extern SGOptions gOptions;

void SGOptionsLoad();   // 从注册表读
void SGOptionsSave();   // 写回注册表

//------------------------------ 小工具 -------------------------------------
inline HWND SGMainWindow()
{
    HWND h = ::GetActiveWindow();
    if (!h) h = ::GetForegroundWindow();
    return h;
}

// 弹一个提示框（不依赖 AI 的 UI 套件，避免不同 SDK 版本差异）
void SGSayf(const wchar_t* fmt, ...);

// UTF-8（源码字面量）→ ai::UnicodeString
// 必须显式指定 UTF-8：默认的 kAIPlatformCharacterEncoding 在中文 Windows 上是 GBK。
inline ai::UnicodeString SGText(const char* utf8)
{
    return ai::UnicodeString(utf8, kAIUTF8CharacterEncoding);
}

//----------------------------------------------------------------------------
// 诊断日志
//
// 插件的失败点如果只是 return kNoErr，用户看到的就是“点了没反应”，
// 没法排查。所有可能失败的地方都往下面这个日志里写一行，位置：
//     %TEMP%\AiSmartGroup.log        （UTF-8，带时间戳，只追加）
//----------------------------------------------------------------------------
void SGLog(const char* utf8fmt, ...);
std::wstring SGLogPathW();

#endif // SG_PLUGIN_H
