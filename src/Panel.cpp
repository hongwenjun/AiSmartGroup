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

// 内容区窗口的建立/自愈（定义在文件后面，回调里要用，先声明）
bool SGEnsureContent();

//------------------------------ 面板尺寸 ------------------------------------
//
// v1.2.8：面板去掉了两行勾选项（“只在同一图层内群组”“完成后选中结果”），
// 内容自然高度从 252 降到约 200，所以最小/默认尺寸跟着收。
//   · 内容区固定部分：上边距 12 + 容差行 24 + 间隙 8 + 2×22 勾选 + 间隙 6
//                    + 按钮 30 + 间隙 12 = 136
//   · 状态区至少留 2 行（约 34）+ 底部签名 18 → 188 左右
const int kPanelW        = 244;
const int kPanelMinH     = 196;
const int kPanelDefaultH = 204;   // 默认/停靠中的推荐高度（状态区约 3 行）
// 记住上次尺寸时顺带记一个“版式版本”：老版本存下来的 252 是给 4 行用的，
// 换了版式就一次性换成新默认高度，用户不用自己再拖一遍。
const DWORD kPanelLayoutVer = 2;

//------------------------------ 面板状态（下次启动要还原什么） ---------------
//
// AIPanelSuite 只管“这一次运行”：
//   · 没有“记住上次是否显示”的接口；
//   · 没有停靠组的读写接口（文档里 Move 对停靠中的面板是空操作）。
// 所以开关、尺寸、位置只能自己存注册表（Software\AI Smart Group），
// 下次 AI 启动完成时（kAIApplicationStartedNotifier）再照着建一遍。
// SDK 文档对那个通知的原话就是：适合恢复插件窗口的位置和可见性。
struct SGPanelPrefs {
    bool autoOpen  = true;    // 启动时自动打开面板（弹出菜单里可关）
    bool wasClosed = false;   // 上次是用户主动关掉的（主动关就别自动弹）
    bool hasRect   = false;   // 下面这个 rect 有效
    RECT rect      = { 0, 0, 0, 0 };   // 屏幕坐标（含面板外框）
    int  innerW    = 0;       // 内容区尺寸，恢复时喂给 SetSize
    int  innerH    = 0;
    DWORD layoutVer = 0;      // 记下这份尺寸是按哪一版版式存的（见 kPanelLayoutVer）
    bool minimized = false;
};

SGPanelPrefs gPanelPrefs;
bool         gDestroying = false;   // Destroy 期间不响应回调，免得把状态写反
// v1.2.5：关闭回调自己的重入保护。AI 会对 Show(false) 再回一次“关闭”，
// 原来回调里又调 Show(false)，两者互相触发，每秒两千次，AI 直接卡死。
bool         gPanelClosing = false;

const wchar_t* kPanelRegKey = L"Software\\AI Smart Group";

bool SGRegReadDword(const wchar_t* name, DWORD& out)
{
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kPanelRegKey, 0, KEY_QUERY_VALUE, &key)
        != ERROR_SUCCESS)
        return false;

    DWORD cb = sizeof(out), type = 0;
    const bool ok = (::RegQueryValueExW(key, name, nullptr, &type,
                                        reinterpret_cast<LPBYTE>(&out), &cb) == ERROR_SUCCESS)
                    && type == REG_DWORD && cb == sizeof(out);
    ::RegCloseKey(key);
    return ok;
}

void SGRegWriteDword(const wchar_t* name, DWORD v)
{
    HKEY key = nullptr;
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, kPanelRegKey, 0, nullptr, 0,
                          KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    ::RegSetValueExW(key, name, 0, REG_DWORD,
                     reinterpret_cast<const BYTE*>(&v), sizeof(v));
    ::RegCloseKey(key);
}

bool SGRegReadRect(const wchar_t* name, RECT& out)
{
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kPanelRegKey, 0, KEY_QUERY_VALUE, &key)
        != ERROR_SUCCESS)
        return false;

    DWORD cb = sizeof(RECT), type = 0;
    const bool ok = (::RegQueryValueExW(key, name, nullptr, &type,
                                        reinterpret_cast<LPBYTE>(&out), &cb) == ERROR_SUCCESS)
                    && type == REG_BINARY && cb == sizeof(RECT);
    ::RegCloseKey(key);
    return ok;
}

void SGRegWriteRect(const wchar_t* name, const RECT& r)
{
    HKEY key = nullptr;
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, kPanelRegKey, 0, nullptr, 0,
                          KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    ::RegSetValueExW(key, name, 0, REG_BINARY,
                     reinterpret_cast<const BYTE*>(&r), sizeof(r));
    ::RegCloseKey(key);
}

int SGRealToInt(AIReal v)
{
    return static_cast<int>(v >= 0.0 ? v + 0.5 : v - 0.5);
}

// 面板当前的真实位置/尺寸/折叠状态 → gPanelPrefs（只动内存）
void SGCaptureGeometry()
{
    if (!gPanel || !sAIPanel) return;

    AIRealRect r;
    if (sAIPanel->GetPosition(gPanel, r) == kNoErr) {
        gPanelPrefs.rect.left   = SGRealToInt(r.left);
        gPanelPrefs.rect.top    = SGRealToInt(r.top);
        gPanelPrefs.rect.right  = SGRealToInt(r.right);
        gPanelPrefs.rect.bottom = SGRealToInt(r.bottom);
        gPanelPrefs.hasRect = (gPanelPrefs.rect.right - gPanelPrefs.rect.left > 40
                               && gPanelPrefs.rect.bottom - gPanelPrefs.rect.top > 40);
    }

    AISize sz;
    if (sAIPanel->GetSize(gPanel, sz) == kNoErr && sz.width >= 80 && sz.height >= 60) {
        gPanelPrefs.innerW = SGRealToInt(sz.width);
        gPanelPrefs.innerH = SGRealToInt(sz.height);
    }

    AIBoolean mini = false;
    if (sAIPanel->IsMinimized(gPanel, mini) == kNoErr) gPanelPrefs.minimized = (mini != 0);
}

// 位置是否还落在当前屏幕里（换了显示器/改了分辨率时别飞到看不见的地方）
bool SGRectOnScreen(const RECT& r)
{
    RECT work;
    ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

    const int w = r.right - r.left;
    const int h = r.bottom - r.top;
    // 至少要有一块能点的区域露在屏幕里
    return (r.left + w / 2) > work.left - w
        && (r.left + w / 2) < work.right + w
        && (r.top + h / 3)   > work.top  - h
        && (r.top + h / 3)   < work.bottom + h;
}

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
    case sgui::kActionToggleReport:
    case sgui::kActionToggleGuides:
        // 面板上的参数就是全局参数：改了就存注册表，参数对话框和命令共用同一份
        gOptions.tolerance     = st.tolerance;
        gOptions.unit          = st.unit;
        gOptions.showReport    = st.showReport;
        gOptions.includeGuides = st.includeGuides;
        SGOptionsSave();
        SGLog("panel: options -> tol=%.3f unit=%d report=%d guides=%d merge=%d",
              gOptions.tolerance, gOptions.unit, (int)gOptions.showReport,
              (int)gOptions.includeGuides, gOptions.mergeLayers);
        return;

    case sgui::kActionGroup: {
        gOptions.tolerance     = st.tolerance;
        gOptions.unit          = st.unit;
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
    // v1.2.5：原来这里一进门就检查 gContent，AI 重建面板框架时句柄会变成
    // “非空但已失效”，MoveWindow 静默失败、内容区永远白板。改成先自愈。
    if (!gPanel || !sAIPanel) return;
    if (!SGEnsureContent()) return;

    AIPanelPlatformWindow win = nullptr;
    if (sAIPanel->GetPlatformWindow(gPanel, win) != kNoErr || !win) return;

    RECT rc;
    ::GetClientRect(reinterpret_cast<HWND>(win), &rc);
    ::MoveWindow(gContent, 0, 0, rc.right, rc.bottom, TRUE);

    // 拉大拉小时顺手记一下尺寸（只更新内存，退出/关闭时才落盘）
    if (!gDestroying) SGCaptureGeometry();
}

void AIAPI SGOnPanelVisibilityChanged(AIPanelRef /*panel*/, AIBoolean isVisible)
{
    if (gDestroying) return;

    const bool nowShown = (isVisible != 0);
    if (nowShown == gPanelShown) return;    // 同一状态重复回调：忽略，别把日志写爆

    gPanelShown = nowShown;
    SGLog("panel: visibility -> %d", gPanelShown ? 1 : 0);
}

void AIAPI SGOnPanelClosed(AIPanelRef /*panel*/)
{
    // ---- v1.2.5 修复：这里是崩溃点 ----
    // 原实现最后有一句 sAIPanel->Show(panel, false)，本意是"确认隐藏"。
    // 但 AI 会把 Show(false) 当成又一次“面板已关闭”，同步/异步地再回调进来，
    // 于是：关闭回调 → Show(false) → 关闭回调 → … 死循环。
    // 2026-12-07 的日志里这串循环每秒约 2100 条、持续 21 秒、写了 4.4 万行，
    // 期间还在不停写注册表（每次 SGPanelSavePrefs），最后 AI 卡死崩溃。
    //
    // 面板被 × 关掉时，AI 自己已经把窗口收起来了，插件不需要、也不应该再隐藏一次。
    // 再加一道 gPanelClosing 防止别的原因造成的重入。
    if (gDestroying || gPanelClosing) return;

    gPanelClosing = true;

    gPanelPrefs.wasClosed = true;      // 这是“主动关”，下次启动别再弹出来
    if (gPanel) {
        SGCaptureGeometry();
        SGPanelSavePrefs();            // 记住关闭 + 当前位置
    }
    gPanelShown = false;
    SGLog("panel: closed by user -> remembered as hidden");

    gPanelClosing = false;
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

    case 108: {                     // 启动时自动打开面板（勾选开关）
        gPanelPrefs.autoOpen = !gPanelPrefs.autoOpen;
        SGPanelSavePrefs();
        if (gFlyout && sAIPanelFlyoutMenu) {
            sAIPanelFlyoutMenu->SetItemMark(gFlyout, 108,
                gPanelPrefs.autoOpen ? kAIPanelFlyoutMenuItemMark_CHECK
                                     : kAIPanelFlyoutMenuItemMark_NONE);
        }
        SGLog("panel: autoOpen -> %d", gPanelPrefs.autoOpen ? 1 : 0);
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
        rc.right  = kPanelW;
        rc.bottom = kPanelDefaultH;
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
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 108, SGText("启动时自动打开面板"));
    sAIPanelFlyoutMenu->AppendSeparator(gFlyout, 106);
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 102, SGText("打开日志文件"));
    sAIPanelFlyoutMenu->AppendSeparator(gFlyout, 107);
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 103, SGText("恢复默认参数"));
    sAIPanelFlyoutMenu->AppendSeparator(gFlyout, 109);
    sAIPanelFlyoutMenu->AppendItem(gFlyout, 104, SGText("关于 兰雅智能群组"));

    // 勾选框状态跟着当前设置在初始化时同步一次
    sAIPanelFlyoutMenu->SetItemMark(gFlyout, 108,
        gPanelPrefs.autoOpen ? kAIPanelFlyoutMenuItemMark_CHECK
                             : kAIPanelFlyoutMenuItemMark_NONE);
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

//----------------------------------------------------------------------------
// 面板状态：读 / 写 / 启动时还原
//----------------------------------------------------------------------------
void SGPanelLoadPrefs()
{
    DWORD v = 0;
    if (SGRegReadDword(L"PanelAutoOpen",  v)) gPanelPrefs.autoOpen  = (v != 0);
    if (SGRegReadDword(L"PanelWasClosed", v)) gPanelPrefs.wasClosed = (v != 0);
    if (SGRegReadDword(L"PanelMinimized", v)) gPanelPrefs.minimized = (v != 0);

    if (SGRegReadDword(L"PanelInnerW", v) && v >= 80)  gPanelPrefs.innerW = static_cast<int>(v);
    if (SGRegReadDword(L"PanelInnerH", v) && v >= 60)  gPanelPrefs.innerH = static_cast<int>(v);

    // 版式换代：老记录的高度是给 4 行勾选项留的，直接用会让面板底部空一大块
    DWORD layoutVer = 0;
    if (!SGRegReadDword(L"PanelLayout", layoutVer) || layoutVer != kPanelLayoutVer) {
        if (gPanelPrefs.innerH > kPanelDefaultH) {
            SGLog("panel prefs: layout v%lu -> clamp inner height %d -> %d",
                  layoutVer, gPanelPrefs.innerH, kPanelDefaultH);
            gPanelPrefs.innerH = kPanelDefaultH;
        }
        gPanelPrefs.layoutVer = kPanelLayoutVer;
    }

    gPanelPrefs.hasRect = SGRegReadRect(L"PanelRect", gPanelPrefs.rect);
    if (gPanelPrefs.hasRect && !SGRectOnScreen(gPanelPrefs.rect)) {
        SGLog("panel prefs: saved rect is off screen -> ignore");
        gPanelPrefs.hasRect = false;
    }

    SGLog("panel prefs: autoOpen=%d wasClosed=%d rect=%ld,%ld,%ld,%ld inner=%dx%d min=%d",
          gPanelPrefs.autoOpen ? 1 : 0, gPanelPrefs.wasClosed ? 1 : 0,
          gPanelPrefs.rect.left, gPanelPrefs.rect.top,
          gPanelPrefs.rect.right, gPanelPrefs.rect.bottom,
          gPanelPrefs.innerW, gPanelPrefs.innerH, gPanelPrefs.minimized ? 1 : 0);
}

void SGPanelSavePrefs()
{
    if (gPanel) SGCaptureGeometry();

    SGRegWriteDword(L"PanelAutoOpen",  gPanelPrefs.autoOpen  ? 1u : 0u);
    SGRegWriteDword(L"PanelWasClosed", gPanelPrefs.wasClosed ? 1u : 0u);
    SGRegWriteDword(L"PanelMinimized", gPanelPrefs.minimized ? 1u : 0u);
    SGRegWriteDword(L"PanelLayout",    kPanelLayoutVer);
    if (gPanelPrefs.innerW > 0) SGRegWriteDword(L"PanelInnerW", static_cast<DWORD>(gPanelPrefs.innerW));
    if (gPanelPrefs.innerH > 0) SGRegWriteDword(L"PanelInnerH", static_cast<DWORD>(gPanelPrefs.innerH));
    if (gPanelPrefs.hasRect)    SGRegWriteRect(L"PanelRect", gPanelPrefs.rect);
}

// AI 启动完成（kAIApplicationStartedNotifier）时调用：
// 按上次的样子把面板建出来，位置/大小/折叠状态一并还原。
void SGPanelOnAppStarted()
{
    if (!sAIPanel || !gPluginRef) {
        SGLog("app started: panel suite/pluginRef missing, skip auto open");
        return;
    }

    const bool wantShow = gPanelPrefs.autoOpen && !gPanelPrefs.wasClosed;
    SGLog("app started: autoOpen=%d wasClosed=%d -> create(show=%d)",
          gPanelPrefs.autoOpen ? 1 : 0, gPanelPrefs.wasClosed ? 1 : 0,
          wantShow ? 1 : 0);

    // 已经不在了才建；菜单里提前点过就只做显示/还原
    const bool created = SGPanelCreate(wantShow);
    if (!created) {
        SGLog("app started: panel create failed");
        return;
    }

    // 启动阶段弹出菜单套件如果还没好，这里补一个
    if (!gFlyout && SGEnsureFlyout() && gPanel && sAIPanel) {
        sAIPanel->SetFlyoutMenu(gPanel, gFlyout);
        SGLog("app started: flyout menu attached");
    }

    if (!wantShow) return;

    // 位置放在 Show 之后：Move 对停靠中的面板无效（SDK 文档），
    // 所以 AI 如果把它放回了原来的面板组，这里不会把它拽出来。
    if (gPanelPrefs.innerW >= 80 && gPanelPrefs.innerH >= 60) {
        AISize sz(gPanelPrefs.innerW, gPanelPrefs.innerH);
        if (sAIPanel->SetSize(gPanel, sz) != kNoErr)
            SGLog("app started: SetSize(%dx%d) failed", gPanelPrefs.innerW, gPanelPrefs.innerH);
    }

    if (gPanelPrefs.hasRect) {
        AIPoint pt;                       // AIPoint 是整数坐标（= Windows POINT）
        pt.h = static_cast<ai::int32>(gPanelPrefs.rect.left);
        pt.v = static_cast<ai::int32>(gPanelPrefs.rect.top);
        const AIErr e = sAIPanel->Move(gPanel, pt);
        SGLog("app started: Move to %ld,%ld -> err %d%s",
              gPanelPrefs.rect.left, gPanelPrefs.rect.top, (int)e,
              e == kNoErr ? "" : " (docked, ignored)");
    }

    if (gPanelPrefs.minimized) sAIPanel->ChangeIsMinimized(gPanel, true);

    SGEnsureContent();
    SGPanelRefresh();
}

// 只在 AI 里登记一个面板对象（外框由 AI 画），不显示、不建内容窗口。
// 目的：让面板在“工作区恢复”之前就存在，AI 才有可能把它放回原来的面板组。
// 内容区要等 kAIApplicationStartedNotifier（AI 的 UI 就绪）再建。
bool SGPanelCreateFrame()
{
    SGEnsureOptionalSuites();

    if (gPanel) return true;

    if (!sAIPanel || !gPluginRef) {
        SGLog("panel: cannot create frame (suite=%p pluginRef=%p)",
              (void*)sAIPanel, (void*)gPluginRef);
        return false;
    }

    SGEnsureFlyout();   // 弹出菜单套件可能还没好，这时 gFlyout 为 NULL（只是缩进菜单里没图标）

    AISize minSize(kPanelW, kPanelMinH);
    AISize prefConst(kPanelW, kPanelDefaultH);
    AISize prefUnconst(kPanelW + 24, kPanelDefaultH + 16);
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

    SGLog("panel: frame created ahead of startup (flyout=%s)",
          gFlyout ? "yes" : "no");
    return true;
}

bool SGPanelCreate(bool show)
{
    if (!SGPanelCreateFrame()) return false;

    if (show) {
        sAIPanel->Show(gPanel, true);
        gPanelShown = true;
        gPanelPrefs.wasClosed = false;
    } else {
        // 上次是用户主动关的：即使 AI 恢复了工作区把它弹出来，这里也压回去
        sAIPanel->Show(gPanel, false);
        gPanelShown = false;
    }

    if (!SGEnsureContent()) {
        SGLog("panel: frame created but content failed");
        return true;      // 面板还在，只是内容没建出来
    }

    SGPanelSyncOptions();
    if (show) {
        gStatusText.clear();
        SGApplyStatus();
    }
    SGLog("panel: created/shown (content %p, dark=%d, shown=%d)", (void*)gContent,
          SGThemeIsDark() ? 1 : 0, gPanelShown ? 1 : 0);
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
        // 用户主动隐藏了：连“启动时自动打开”也要记住这次意图
        gPanelPrefs.wasClosed = true;
        SGCaptureGeometry();
        SGPanelSavePrefs();
        SGLog("panel: hidden by user -> remembered");
    } else if (sAIPanel) {
        sAIPanel->Show(gPanel, true);
        gPanelShown = true;
        gPanelPrefs.wasClosed = false;
        if (gPanel) SGCaptureGeometry();
        SGPanelSavePrefs();
        SGEnsureContent();
        SGPanelRefresh();
        SGLog("panel: shown by user -> remembered");
    }
}

void SGPanelDestroy()
{
    // v1.2.5：先立旗再存状态。原顺序（先 SavePrefs 再置位）在存盘那几步里
    // 仍可能收到 AI 的关闭/尺寸回调，把状态又写回去。
    const bool first = !gDestroying;
    gDestroying = true;
    if (first) SGPanelSavePrefs();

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
    gPanelShown   = false;
    gPanelClosing = false;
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
