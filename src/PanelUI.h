//----------------------------------------------------------------------------
// PanelUI.h -- 面板内容区（纯 Win32 自绘）
//
// 为什么自己画，不用 EDIT/BUTTON/CHECKBOX 控件：
//   Illustrator 2023 的界面是深色的（Adobe Spectrum 风格），
//   原生 Win32 控件画出来是白底灰边，塞进 AI 面板里非常突兀。
//   这里只用 GDI 自绘：背景/文字/边框颜色由调用方按 AI 主题给，
//   控件形状（圆角、勾选框、主按钮）也按 AI 的风格画。
//
// 这一层刻意不引用任何 Illustrator SDK 符号 —— 好处是可以用一个
// 独立的小宿主程序把它渲染出来截图检查（见 test/panel_preview.c），
// 不用装进 Illustrator 才能看效果。
//----------------------------------------------------------------------------
#ifndef SG_PANEL_UI_H
#define SG_PANEL_UI_H

#include <windows.h>
#include <string>

namespace sgui {

// 面板配色：由 Panel.cpp 从 AIUIThemeSuite 取，取不到时用内置的深/浅色
struct Theme {
    bool     dark      = true;
    COLORREF bg        = RGB(50, 50, 50);
    COLORREF text      = RGB(220, 220, 220);
    COLORREF textDim   = RGB(150, 150, 150);
    COLORREF border    = RGB(78, 78, 78);
    COLORREF fieldBg   = RGB(38, 38, 38);
    COLORREF fieldText = RGB(235, 235, 235);
    COLORREF accent    = RGB(20, 115, 230);   // Adobe 蓝
    COLORREF accentText= RGB(255, 255, 255);
};

// 面板上的参数（和 gOptions 一一对应）
struct State {
    double tolerance     = 1.0;
    int    unit          = 0;        // 0 = mm，1 = pt
    bool   sameLayer     = true;
    bool   selectResult  = true;
    bool   showReport    = true;
    bool   includeGuides = true;
    std::wstring status;             // 状态区文字（可多行）
};

// 用户动作
enum Action {
    kActionNone = 0,
    kActionGroup,        // 主按钮：智能群组
    kActionOptions,      // 打开参数对话框
    kActionUnit,         // mm/pt 切换
    kActionTolerance,    // 容差被改过（回车确认）
    kActionToggleSameLayer,
    kActionToggleSelect,
    kActionToggleReport,
    kActionToggleGuides
};

// action 回调：宿主在里面执行命令
typedef void (*ActionFn)(int action, void* userData);

bool RegisterClass(HINSTANCE hInst);

// 建内容窗口（parent 是 AI 面板给的平台窗口；inst 是插件 DLL 的句柄）
HWND Create(HINSTANCE inst, HWND parent, int x, int y, int w, int h,
            const Theme& theme, ActionFn fn, void* userData);

// 用 state 刷新界面（容差输入框会被重写）
void SetState(HWND hContent, const State& state);

// 只改状态区文字
void SetStatus(HWND hContent, const std::wstring& text);

// 主题变化（AI 切成深色/浅色）后重绘
void SetTheme(HWND hContent, const Theme& theme);

// 读回当前参数（容差已从输入框解析过）
State GetState(HWND hContent);

// 自测用：某个动作对应的控件矩形（找不到返回全 0 的矩形）
RECT GetWidgetRect(HWND hContent, int action);

} // namespace sgui

#endif // SG_PANEL_UI_H
