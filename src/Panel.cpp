//----------------------------------------------------------------------------
// Panel.cpp -- 把“智能群组”装进 Illustrator 2023 的原生浮动面板（菜单名：群组面板）
//
// 面板的生命周期：
//   SGPanelToggle() → SGPanelCreate() → AIPanelSuite::Create()
//                                    → GetPlatformWindow() 拿到内容区 HWND
//                                    → 建自绘内容窗口（PanelUI）
//   退出（kAIApplicationShutdownNotifier）→ SGPanelDestroy()
//
// 注意：面板对象必须由 Illustrator 自己销毁（AIPanelSuite::Destroy），
// 不然下次启动 AI 会在 Window 菜单里留下一个空壳。
//----------------------------------------------------------------------------
#include "Plugin.h"
#include "Suites.h"
#include "Commands.h"
#include "OptionsDialog.h"
#include "Panel.h"
#include "PanelUI.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace {

AIPanelRef           gPanel       = nullptr;
AIPanelFlyoutMenuRef gFlyout      = nullptr;
HWND                 gContent     = nullptr;
bool                 gPanelShown  = false;
std::wstring         gStatusText;

//------------------------------ 主题 ----------------------------------------

COLORREF SGMixColor(COLORREF a, COLORREF b, double t)
{
    if (t <= 0.0) return a;
    if (t >= 1.0) return b;
    const int r = static_cast<int>(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5);
    const int g = static_cast<int>(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5);
    const int bl = static_cast<int>(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5);
    return RGB(r, g, bl);
}

COLORREF SGThemeColor(ai::int32 component, COLORREF fallback)
{
    if (!sAIUITheme || !sAIUITheme->GetUIThemeColor) return fallback;

    AIUIThemeColor c;
    if (sAIUITheme->GetUIThemeColor(kAIUIThemeSelectorPanel, component, c) != kNoErr)
        return fallback;

    auto q = [](AIReal v) {
        int i = static_cast<int>(v * 255.0 + 0.5);
        return i < 0 ? 0 : (i > 255 ? 255 : i);
    };
    return RGB(q(c.red), q(c.green), q(c.blue));
}

bool SGThemeIsDark()
{
    if (sAIUITheme && sAIUITheme->IsUIThemeDark) return sAIUITheme->IsUIThemeDark() != 0;
    return true;   // AI 2023 默认是深色
}

sgui::Theme SGReadTheme()
{
    const bool dark = SGThemeIsDark();

    sgui::Theme t;
    t.dark      = dark;
    t.bg        = SGThemeColor(kAIUIComponentColorBackground,
                               dark ? RGB(50, 50, 50) : RGB(242, 242, 242));
    t.text      = SGThemeColor(kAIUIComponentColorText,
                               dark ? RGB(220, 220, 220) : RGB(32, 32, 32));
    t.border    = SGThemeColor(kAIUIComponentColorBorder,
                               dark ? RGB(80, 80, 80) : RGB(200, 200, 200));
    t.fieldBg   = SGThemeColor(kAIUIComponentColorEditTextBackground,
                               dark ? RGB(38, 38, 38) : RGB(255, 255, 255));
    t.fieldText = SGThemeColor(kAIUIComponentColorEditText,
                               dark ? RGB(238, 238, 238) : RGB(20, 20, 20));

    t.textDim   = SGMixColor(t.text, t.bg, 0.45);
    t.accent    = RGB(20, 115, 230);      // Adobe 蓝，深浅主题通用
    t.accentText= RGB(255, 255, 255);
    return t;
}

//------------------------------ 状态区 --------------------------------------

void SGApplyStatus()
{
    if (gContent && !::IsWindow(gContent)) gContent = nullptr;
    if (!gContent) return;
    sgui::SetStatus(gContent, gStatusText);
}

//------------------------------ 应用上下文 ----------------------------------
//
// 面板上的按钮是“操作系统直接调过来的”，不是 Illustrator 派发的插件消息。
// 这种时机 AI 没有建立应用上下文（AIContext.h 原文：if a plug-in is called
// directly by the operating system, Illustrator has not established the
// context），于是：
//     sAIDocument->GetDocument()      -> kNoDocumentErr（'DOC?'）
//     sAIArtSet->SelectedArtSet()     -> 失败，选择永远是 0 个
// 结果就是“面板里点了按钮，什么都不发生”。
//
// 所以凡是面板里要碰图稿的命令，都要自己 PushAppContext / PopAppContext。
// 顺带的好处：一个上下文内的所有改动会被并成一步撤销。
class SGAppContextScope {
public:
    explicit SGAppContextScope(const char* what) : fWhat(what ? what : "?")
    {
        SGEnsureOptionalSuites();

        if (!sAIAppContext) {
            SGLog("panel: AIAppContextSuite missing -> \"%s\" runs without context", fWhat);
            return;
        }

        // 已经有上下文，而且当前文档拿得到 —— 说明这次调用本来就处在 AI 的派遣里，
        // 不用再压栈。反过来，有上下文却取不到文档，那就是坏上下文，照样自己建一个。
        if (sAIAppContext->DoesAppContextExist()) {
            AIDocumentHandle doc = nullptr;
            if (sAIDocument && sAIDocument->GetDocument(&doc) == kNoErr && doc) {
                SGLog("panel: app context already valid for \"%s\"", fWhat);
                return;
            }
            SGLog("panel: app context exists but no document -> push a fresh one");
        }

        const ASErr err = sAIAppContext->PushAppContext(gPluginRef, &fCtx);
        if (err != kNoErr || !fCtx) {
            SGLog("panel: PushAppContext failed (err %d) for \"%s\"", (int)err, fWhat);
            fCtx = nullptr;
            return;
        }
        SGLog("panel: pushed app context for \"%s\" (ctx=%p)", fWhat, (void*)fCtx);
    }

    ~SGAppContextScope()
    {
        if (fCtx && sAIAppContext) {
            sAIAppContext->PopAppContext(fCtx);
            SGLog("panel: popped app context (%s)", fWhat);
        }
    }

    SGAppContextScope(const SGAppContextScope&) = delete;
    SGAppContextScope& operator=(const SGAppContextScope&) = delete;

    bool active() const { return fCtx != nullptr; }

private:
    const char*        fWhat;
    AIAppContextHandle fCtx = nullptr;
};

//------------------------------ 内容区动作 ----------------------------------

void SGOnContentAction(int action, void* /*userData*/)
{
    if (!gContent) return;

    const sgui::State st = sgui::GetState(gContent);

    switch (action) {
    case sgui::kActionUnit:
    case sgui::kActionTolerance:
    case sgui::kActionToggleSameLayer:
    case sgui::kActionToggleSelect:
    case sgui::kActionToggleReport:
    case sgui::kActionToggleGuides:
        // 面板上的参数就是全局参数：改了就存注册表，菜单命令也用同一份
        gOptions.tolerance     = st.tolerance;
        gOptions.unit          = st.unit;
        gOptions.sameLayer     = st.sameLayer;
        gOptions.selectResult  = st.selectResult;
        gOptions.showReport    = st.showReport;
        gOptions.includeGuides = st.includeGuides;
        SGOptionsSave();
        SGLog("panel: options -> tol=%.3f unit=%d sameLayer=%d select=%d report=%d guides=%d",
              gOptions.tolerance, gOptions.unit, (int)gOptions.sameLayer,
              (int)gOptions.selectResult, (int)gOptions.showReport,
              (int)gOptions.includeGuides);
        return;

    case sgui::kActionGroup: {
        gOptions.tolerance     = st.tolerance;
        gOptions.unit          = st.unit;
        gOptions.sameLayer     = st.sameLayer;
        gOptions.selectResult  = st.selectResult;
        gOptions.showReport    = st.showReport;
        gOptions.includeGuides = st.includeGuides;
        SGOptionsSave();

        std::wstring summary;
        {
            // 关键：先建立应用上下文，否则拿不到文档和选择
            SGAppContextScope ctx("smart group");
            SGRunSmartGroup(false, &summary);   // 面板跑：结果写在状态区，不弹统计框
        }

        // 命令跑完的“现在”再刷一次参数，避免把旧值写回去
        gStatusText = summary.empty() ? std::wstring(L"执行完成，但没有返回结果。") : summary;
        SGApplyStatus();
        SGPanelSyncOptions();
        ::InvalidateRect(gContent, nullptr, FALSE);
        return;
    }

    default:
        return;
    }
}

//------------------------------ 面板回调 ------------------------------------

void AIAPI SGOnPanelSizeChanged(AIPanelRef /*panel*/)
{
    if (!gPanel || !gContent || !sAIPanel) return;

    AIPanelPlatformWindow win = nullptr;
    if (sAIPanel->GetPlatformWindow(gPanel, win) != kNoErr || !win) return;

    RECT rc;
    ::GetClientRect(reinterpret_cast<HWND>(win), &rc);
    ::MoveWindow(gContent, 0, 0, rc.right, rc.bottom, TRUE);
}

void AIAPI SGOnPanelVisibilityChanged(AIPanelRef /*panel*/, AIBoolean isVisible)
{
    gPanelShown = (isVisible != 0);
}

void AIAPI SGOnPanelClosed(AIPanelRef panel)
{
    // 用户点了面板上的关闭按钮：只是隐藏，不销毁（下次点菜单能秒开）
    if (sAIPanel && panel) sAIPanel->Show(panel, false);
    gPanelShown = false;
}

void AIAPI SGOnPanelFlyout(AIPanelRef /*panel*/, ai::uint32 itemID)
{
    switch (itemID) {
    case 101:                       // 参数设置…
        if (SGShowOptionsDialog(gOptions)) {
            SGOptionsSave();
            SGPanelSyncOptions();
        }
        break;

    case 102: {                     // 打开日志
        const std::wstring path = SGLogPathW();
        ::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }

    case 103: {                     // 恢复默认参数
        if (::MessageBoxW(gContent ? ::GetParent(gContent) : SGMainWindow(),
                          L"把所有参数恢复成默认值？",
                          L"兰雅智能群组", MB_YESNO | MB_ICONQUESTION) != IDYES)
            return;

        SGOptions def;
        gOptions = def;
        SGOptionsSave();
        SGPanelSyncOptions();
        SGLog("panel: options reset to default");
        break;
    }

    case 104:                       // 关于
        SGCmdAbout();
        break;

    default:
        break;
    }
}

// 内容区窗口可能被 Illustrator 连父窗口一起销毁（比如面板框架重建），
// 所以每次用之前都确认一下：句柄还在就直接用，没了就按当前客户区重建。
bool SGEnsureContent()
{
    if (gContent && !::IsWindow(gContent)) {
        SGLog("panel: content window %p is gone, recreate", (void*)gContent);
        gContent = nullptr;
    }
    if (gContent) return true;
    if (!gPanel || !sAIPanel) return false;

    AIPanelPlatformWindow win = nullptr;
    if (sAIPanel->GetPlatformWindow(gPanel, win) != kNoErr || !win) return false;

    RECT rc;
    ::GetClientRect(reinterpret_cast<HWND>(win), &rc);
    if (rc.right <= 0 || rc.bottom <= 0) {
        rc.right  = 244;
        rc.bottom = 252;
    }

    gContent = sgui::Create(gInstance, reinterpret_cast<HWND>(win),
                            0, 0, rc.right, rc.bottom,
                            SGReadTheme(), &SGOnContentAction, nullptr);
    if (!gContent) {
        SGLog("panel: content window create failed (err %lu)", ::GetLastError());
        return false;
    }
    return true;
}

//------------------------------ 弹出菜单 ------------------------------------

bool SGEnsureFlyout()
{
    if (gFlyout) return true;
    if (!sAIPanelFlyoutMenu) return false;

    if (sAIPanelFlyoutMenu->Create(gFlyout) != kNoErr || !gFlyout) {
        gFlyout = nullptr;
        SGLog("panel: flyout menu create failed");
        return false;
    }

    sAIPanelFlyoutMenu->AppendItem(gFlyout, 101, SGText("参数设置…"));
    sAIPanelFlyoutMenu->AppendSeparator(gFlyout, 105);
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 102, SGText("打开日志文件"));
    sAIPanelFlyoutMenu->AppendSeparator(gFlyout, 106);
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 103, SGText("恢复默认参数"));
    sAIPanelFlyoutMenu->AppendSeparator(gFlyout, 107);
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 104, SGText("关于 兰雅智能群组"));
    return true;
}

} // namespace

//----------------------------------------------------------------------------
// 对外接口
//----------------------------------------------------------------------------
bool SGPanelExists()
{
    return gPanel != nullptr;
}

bool SGPanelCreate()
{
    SGEnsureOptionalSuites();

    if (gPanel) {
        if (sAIPanel) sAIPanel->Show(gPanel, true);
        gPanelShown = true;
        SGEnsureContent();
        SGPanelRefresh();
        return true;
    }

    if (!sAIPanel || !gPluginRef) {
        SGLog("panel: cannot create (suite=%p pluginRef=%p)", (void*)sAIPanel, (void*)gPluginRef);
        return false;
    }

    SGEnsureFlyout();

    AISize minSize(244, 252);
    AISize prefConst(244, 264);
    AISize prefUnconst(268, 280);
    AISize maxSize(1200, 2000);

    const AIErr err = sAIPanel->Create(gPluginRef,
                                       SGText("com.lyvba.smartgroup.panel"),
                                       SGText("兰雅智能群组"),
                                       1, minSize, true, gFlyout, nullptr, gPanel);
    if (err != kNoErr || !gPanel) {
        SGLog("panel: AIPanelSuite::Create failed (err %d)", (int)err);
        gPanel = nullptr;
        return false;
    }

    sAIPanel->SetSizes(gPanel, minSize, prefUnconst, prefConst, maxSize);
    sAIPanel->SetSizeChangedNotifyProc(gPanel, SGOnPanelSizeChanged);
    sAIPanel->SetVisibilityChangedNotifyProc(gPanel, SGOnPanelVisibilityChanged);
    sAIPanel->SetClosedNotifyProc(gPanel, SGOnPanelClosed);
    sAIPanel->SetFlyoutMenuProc(gPanel, SGOnPanelFlyout);

    sAIPanel->Show(gPanel, true);
    gPanelShown = true;

    if (!SGEnsureContent()) {
        SGLog("panel: frame created but content failed");
        return true;      // 面板还在，只是内容没建出来
    }

    SGPanelSyncOptions();
    gStatusText.clear();
    SGApplyStatus();
    SGLog("panel: created (content %p, dark=%d)", (void*)gContent,
          SGThemeIsDark() ? 1 : 0);
    return true;
}

void SGPanelToggle()
{
    if (!gPanel) {
        if (!SGPanelCreate()) SGSayf(L"无法创建面板。\n\n请查看日志：%s", SGLogPathW().c_str());
        return;
    }

    AIBoolean shown = false;
    if (sAIPanel && sAIPanel->IsShown(gPanel, shown) == kNoErr && shown) {
        sAIPanel->Show(gPanel, false);
        gPanelShown = false;
    } else if (sAIPanel) {
        sAIPanel->Show(gPanel, true);
        gPanelShown = true;
        SGEnsureContent();
        SGPanelRefresh();
    }
}

void SGPanelDestroy()
{
    if (gContent) {
        ::DestroyWindow(gContent);
        gContent = nullptr;
    }
    if (gPanel && sAIPanel) {
        sAIPanel->Destroy(gPanel);
        gPanel = nullptr;
    }
    if (gFlyout && sAIPanelFlyoutMenu) {
        sAIPanelFlyoutMenu->Destroy(gFlyout);
        gFlyout = nullptr;
    }
    gPanelShown = false;
}

void SGPanelRefresh()
{
    if (gContent && !::IsWindow(gContent)) gContent = nullptr;
    if (!gContent) return;
    sgui::SetTheme(gContent, SGReadTheme());
    SGPanelSyncOptions();
}

void SGPanelSyncOptions()
{
    if (gContent && !::IsWindow(gContent)) gContent = nullptr;
    if (!gContent) return;

    sgui::State st;
    st.tolerance     = gOptions.tolerance;
    st.unit          = gOptions.unit;
    st.sameLayer     = gOptions.sameLayer;
    st.selectResult  = gOptions.selectResult;
    st.showReport    = gOptions.showReport;
    st.includeGuides = gOptions.includeGuides;
    st.status        = gStatusText;
    sgui::SetState(gContent, st);
}

void SGPanelSetStatusf(const wchar_t* fmt, ...)
{
    if (!fmt) return;
    wchar_t buf[1024] = { 0 };
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);

    gStatusText = buf;
    SGApplyStatus();
}
