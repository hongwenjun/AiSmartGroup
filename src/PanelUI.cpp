//----------------------------------------------------------------------------
// PanelUI.cpp -- 面板内容区的自绘实现（不依赖 Illustrator SDK）
//----------------------------------------------------------------------------
#include "PanelUI.h"

#include <windowsx.h>
#include <commctrl.h>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <vector>

#pragma comment(lib, "comctl32.lib")

namespace sgui {
namespace {

const wchar_t* kClassName = L"SGLanYaPanelContent";

const int kIdTolEdit = 2001;

struct Widget {
    int  action = kActionNone;
    RECT rc{};
};

struct Ctx {
    Theme      theme;
    State      state;
    ActionFn   fn  = nullptr;
    void*      ud  = nullptr;

    HWND       edit      = nullptr;
    HFONT      font      = nullptr;
    HFONT      fontSmall = nullptr;
    HBRUSH     editBrush = nullptr;
    int        dpi       = 96;

    std::vector<Widget> widgets;
    RECT       editRc{};
    RECT       statusRc{};

    int        hover = kActionNone;
    int        pressed = kActionNone;
    bool       tracking = false;
};

//------------------------------ 小工具 --------------------------------------

int Scale(int v, int dpi) { return MulDiv(v, dpi, 96); }

int Clamp255(double v)
{
    const int i = static_cast<int>(v * 255.0 + 0.5);
    return i < 0 ? 0 : (i > 255 ? 255 : i);
}

COLORREF Mix(COLORREF a, COLORREF b, double t)
{
    if (t <= 0.0) return a;
    if (t >= 1.0) return b;
    const int r = static_cast<int>(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5);
    const int g = static_cast<int>(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5);
    const int bl = static_cast<int>(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5);
    return RGB(r, g, bl);
}

void RoundFill(HDC dc, const RECT& r, int radius,
               COLORREF fill, COLORREF border, int borderW = 1)
{
    if (r.right <= r.left || r.bottom <= r.top) return;

    HBRUSH br = ::CreateSolidBrush(fill);
    HPEN   pn = (border == CLR_INVALID)
                    ? static_cast<HPEN>(::GetStockObject(NULL_PEN))
                    : ::CreatePen(PS_SOLID, borderW, border);

    HGDIOBJ oldBr = ::SelectObject(dc, br);
    HGDIOBJ oldPn = ::SelectObject(dc, pn);

    const int d = radius * 2;
    ::RoundRect(dc, r.left, r.top, r.right, r.bottom, d, d);

    ::SelectObject(dc, oldBr);
    ::SelectObject(dc, oldPn);
    if (border != CLR_INVALID) ::DeleteObject(pn);
    ::DeleteObject(br);
}

void DrawCheckMark(HDC dc, const RECT& box, COLORREF color)
{
    const int w = box.right - box.left;
    const int h = box.bottom - box.top;

    POINT p[3];
    p[0].x = box.left + w * 24 / 100; p[0].y = box.top + h * 52 / 100;
    p[1].x = box.left + w * 42 / 100; p[1].y = box.top + h * 70 / 100;
    p[2].x = box.left + w * 76 / 100; p[2].y = box.top + h * 30 / 100;

    HPEN pen = ::CreatePen(PS_SOLID, (h >= 16 ? 2 : 1), color);
    HGDIOBJ old = ::SelectObject(dc, pen);
    ::Polyline(dc, p, 3);
    ::SelectObject(dc, old);
    ::DeleteObject(pen);
}

void TextOut2(HDC dc, const wchar_t* s, RECT r, UINT flags, COLORREF color, HFONT font)
{
    HGDIOBJ oldF = ::SelectObject(dc, font);
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, color);
    ::DrawTextW(dc, s, -1, &r, flags);
    ::SelectObject(dc, oldF);
}

HFONT MakeFont(int px, bool bold, int dpi)
{
    LOGFONTW lf = {};
    lf.lfHeight  = -MulDiv(px, dpi, 96);
    lf.lfWeight  = bold ? FW_SEMIBOLD : FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    return ::CreateFontIndirectW(&lf);
}

int DpiOf(HWND h)
{
    typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow pfn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE u = ::GetModuleHandleW(L"user32.dll");
        if (u) pfn = reinterpret_cast<PFN_GetDpiForWindow>(
            ::GetProcAddress(u, "GetDpiForWindow"));
    }
    if (pfn) {
        const UINT d = pfn(h);
        if (d >= 72 && d <= 480) return static_cast<int>(d);
    }
    HDC dc = ::GetDC(h);
    const int d = dc ? ::GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ::ReleaseDC(h, dc);
    return (d >= 72 && d <= 480) ? d : 96;
}

//------------------------------ 布局 ----------------------------------------

void Layout(Ctx* c, int w, int h)
{
    c->widgets.clear();
    if (w <= 0 || h <= 0) return;

    const int M     = Scale(12, c->dpi);
    const int gap   = Scale(6,  c->dpi);
    const int rowH  = Scale(24, c->dpi);
    const int chkH  = Scale(22, c->dpi);
    const int labelW= Scale(34, c->dpi);
    const int unitW = Scale(46, c->dpi);

    int y = M;

    // ---- 第 1 行：容差 + 单位 ----
    int editW = w - M * 2 - labelW - gap * 2 - unitW;
    if (editW < Scale(56, c->dpi)) editW = Scale(56, c->dpi);

    c->editRc.left   = M + labelW + gap;
    c->editRc.top    = y;
    c->editRc.right  = c->editRc.left + editW;
    c->editRc.bottom = y + rowH;

    Widget unit;
    unit.action  = kActionUnit;
    unit.rc.left = w - M - unitW;
    unit.rc.top  = y;
    unit.rc.right= w - M;
    unit.rc.bottom = y + rowH;
    c->widgets.push_back(unit);

    y += rowH + Scale(8, c->dpi);

    // ---- 4 个勾选项 ----
    const int optIds[4] = { kActionToggleSameLayer, kActionToggleSelect,
                            kActionToggleReport,    kActionToggleGuides };
    for (int i = 0; i < 4; ++i) {
        Widget cb;
        cb.action   = optIds[i];
        cb.rc.left  = M;
        cb.rc.top   = y;
        cb.rc.right = w - M;
        cb.rc.bottom= y + chkH;
        c->widgets.push_back(cb);
        y += chkH;
    }

    y += Scale(6, c->dpi);

    // ---- 主按钮 ----
    Widget primary;
    primary.action   = kActionGroup;
    primary.rc.left  = M;
    primary.rc.top   = y;
    primary.rc.right = w - M;
    primary.rc.bottom= y + Scale(30, c->dpi);
    c->widgets.push_back(primary);

    y = primary.rc.bottom + Scale(12, c->dpi);

    // ---- 状态区 ----
    c->statusRc.left   = M;
    c->statusRc.top    = y;
    c->statusRc.right  = w - M;
    c->statusRc.bottom = h - Scale(18, c->dpi);
    if (c->statusRc.bottom < c->statusRc.top + Scale(20, c->dpi))
        c->statusRc.bottom = c->statusRc.top + Scale(20, c->dpi);
    if (c->statusRc.bottom > h - 2) c->statusRc.bottom = h - 2;
}

//------------------------------ 取值 ----------------------------------------

bool CheckTolerance(const std::wstring& s, double* out)
{
    if (!out) return false;
    wchar_t* end = nullptr;
    const double v = wcstod(s.c_str(), &end);
    if (end == s.c_str()) return false;
    while (end && *end == L' ') ++end;
    if (end && *end != L'\0') return false;
    if (v != v || v < -1000.0 || v > 1000.0) return false;
    *out = v;
    return true;
}

std::wstring EditText(HWND e)
{
    wchar_t buf[64] = { 0 };
    if (e) ::GetWindowTextW(e, buf, _countof(buf));
    return std::wstring(buf);
}

void PutTolerance(Ctx* c, double v)
{
    if (!c->edit) return;
    wchar_t buf[64] = { 0 };
    swprintf_s(buf, L"%.2f", v);
    ::SetWindowTextW(c->edit, buf);
}

// 把输入框里的数字收进 state；非法输入就还原成上一个有效值
bool CommitTolerance(Ctx* c)
{
    double v = 0.0;
    if (!CheckTolerance(EditText(c->edit), &v)) {
        PutTolerance(c, c->state.tolerance);
        return false;
    }
    const bool changed = (v != c->state.tolerance);
    c->state.tolerance = v;
    PutTolerance(c, v);
    return changed;
}

void Notify(Ctx* c, int action)
{
    if (c->fn) c->fn(action, c->ud);
}

//------------------------------ 绘制 ----------------------------------------

void Draw(Ctx* c, HDC dc, int w, int h)
{
    const Theme& t = c->theme;

    // 背景
    HBRUSH bg = ::CreateSolidBrush(t.bg);
    RECT all = { 0, 0, w, h };
    ::FillRect(dc, &all, bg);
    ::DeleteObject(bg);

    const int M = Scale(12, c->dpi);

    // ---- 容差标签 ----
    {
        RECT r = { M, c->editRc.top, M + Scale(34, c->dpi), c->editRc.bottom };
        TextOut2(dc, L"容差", r, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
                 t.text, c->font);
    }

    // ---- 输入框底框（真正的 EDIT 子窗口画在上面）----
    {
        RECT r = c->editRc;
        ::InflateRect(&r, 1, 1);
        RoundFill(dc, r, Scale(4, c->dpi), t.fieldBg, t.border);
    }

    // ---- 单位按钮 ----
    for (const Widget& wg : c->widgets) {
        const bool hover   = (wg.action == c->hover) && (c->hover != kActionNone);
        const bool pressed = (wg.action == c->pressed);

        switch (wg.action) {
        case kActionUnit: {
            const COLORREF fill = pressed ? Mix(t.fieldBg, t.text, 0.18)
                                   : hover  ? Mix(t.fieldBg, t.text, 0.10)
                                            : t.fieldBg;
            RoundFill(dc, wg.rc, Scale(4, c->dpi), fill, t.border);
            TextOut2(dc, (c->state.unit == 0) ? L"mm" : L"pt", wg.rc,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE, t.fieldText, c->fontSmall);
            break;
        }

        case kActionToggleSameLayer:
        case kActionToggleSelect:
        case kActionToggleReport:
        case kActionToggleGuides: {
            bool checked = false;
            const wchar_t* label = L"";
            switch (wg.action) {
            case kActionToggleSameLayer: checked = c->state.sameLayer;     label = L"只在同一图层内群组"; break;
            case kActionToggleSelect:    checked = c->state.selectResult;  label = L"完成后选中结果";     break;
            case kActionToggleReport:    checked = c->state.showReport;    label = L"完成后显示统计";     break;
            default:                     checked = c->state.includeGuides; label = L"辅助线计入外框";     break;
            }

            const int bs = Scale(14, c->dpi);
            RECT box;
            box.left   = wg.rc.left + 1;
            box.top    = wg.rc.top + (wg.rc.bottom - wg.rc.top - bs) / 2;
            box.right  = box.left + bs;
            box.bottom = box.top + bs;

            if (checked) {
                RoundFill(dc, box, Scale(3, c->dpi),
                          hover ? Mix(t.accent, t.accentText, 0.12) : t.accent,
                          CLR_INVALID);
                DrawCheckMark(dc, box, t.accentText);
            } else {
                RoundFill(dc, box, Scale(3, c->dpi), t.fieldBg,
                          hover ? Mix(t.border, t.text, 0.35) : t.border);
            }

            RECT tr = wg.rc;
            tr.left = box.right + Scale(8, c->dpi);
            TextOut2(dc, label, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
                     checked ? t.text : Mix(t.text, t.bg, 0.25), c->font);
            break;
        }

        case kActionGroup: {
            const COLORREF fill = pressed ? Mix(t.accent, RGB(0, 0, 0), 0.22)
                                   : hover  ? Mix(t.accent, RGB(255, 255, 255), 0.12)
                                            : t.accent;
            RoundFill(dc, wg.rc, Scale(5, c->dpi), fill, CLR_INVALID);
            TextOut2(dc, L"智能群组", wg.rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE,
                     t.accentText, c->font);
            break;
        }

        default:
            break;
        }
    }

    // ---- 分隔线 + 状态区 ----
    {
        RECT sep = { M, c->statusRc.top - Scale(6, c->dpi),
                     w - M, c->statusRc.top - Scale(6, c->dpi) + 1 };
        if (sep.top > 0) {
            HBRUSH b = ::CreateSolidBrush(t.border);
            ::FillRect(dc, &sep, b);
            ::DeleteObject(b);
        }

        const std::wstring& s = c->state.status;
        if (s.empty()) {
            RECT r = c->statusRc;
            TextOut2(dc, L"选中 2 个以上对象，点上面的“智能群组”。",
                     r, DT_LEFT | DT_TOP | DT_WORDBREAK, t.textDim, c->fontSmall);
        } else {
            RECT r = c->statusRc;
            TextOut2(dc, s.c_str(), r, DT_LEFT | DT_TOP | DT_WORDBREAK,
                     t.text, c->fontSmall);
        }

        // 右下角签名（作者信息）
        RECT sig = { c->statusRc.left, h - Scale(16, c->dpi),
                     c->statusRc.right, h - Scale(2, c->dpi) };
        TextOut2(dc, L"兰雅  lyvba.com", sig,
                 DT_RIGHT | DT_BOTTOM | DT_SINGLELINE,
                 Mix(t.textDim, t.bg, 0.25), c->fontSmall);
    }
}

//------------------------------ 交互 ----------------------------------------

int HitTest(Ctx* c, POINT pt)
{
    for (const Widget& w : c->widgets) {
        if (::PtInRect(&w.rc, pt)) return w.action;
    }
    return kActionNone;
}

void Toggle(Ctx* c, int action)
{
    switch (action) {
    case kActionToggleSameLayer: c->state.sameLayer     = !c->state.sameLayer;     break;
    case kActionToggleSelect:    c->state.selectResult  = !c->state.selectResult;  break;
    case kActionToggleReport:    c->state.showReport    = !c->state.showReport;    break;
    case kActionToggleGuides:    c->state.includeGuides = !c->state.includeGuides; break;
    case kActionUnit:            c->state.unit          = (c->state.unit == 0) ? 1 : 0; break;
    default: return;
    }
    ::InvalidateRect(::GetParent(c->edit), nullptr, FALSE);   // 占位，真正重绘见下
}

LRESULT CALLBACK EditSub(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                         UINT_PTR /*id*/, DWORD_PTR ref)
{
    Ctx* c = reinterpret_cast<Ctx*>(ref);
    if (!c) return ::DefSubclassProc(h, msg, wp, lp);

    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        if (CommitTolerance(c)) Notify(c, kActionTolerance);
        Notify(c, kActionGroup);
        ::InvalidateRect(::GetParent(h), nullptr, FALSE);
        return 0;
    }
    if (msg == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN)) {
        // 上下键微调：±0.1（按住 Shift 是 ±1）
        const double step = (::GetKeyState(VK_SHIFT) < 0) ? 1.0 : 0.1;
        double v = c->state.tolerance;
        if (CheckTolerance(EditText(c->edit), &v)) {
            v += (wp == VK_UP) ? step : -step;
            v = std::floor(v * 100.0 + 0.5) / 100.0;
            c->state.tolerance = v;
            PutTolerance(c, v);
            Notify(c, kActionTolerance);
        }
        return 0;
    }
    if (msg == WM_KILLFOCUS) {
        if (CommitTolerance(c)) Notify(c, kActionTolerance);
        ::InvalidateRect(::GetParent(h), nullptr, FALSE);
    }
    return ::DefSubclassProc(h, msg, wp, lp);
}

LRESULT CALLBACK ContentProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    Ctx* c = reinterpret_cast<Ctx*>(::GetWindowLongPtrW(h, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        c = new Ctx();
        c->fn  = reinterpret_cast<ActionFn>(cs->lpCreateParams);
        c->ud  = nullptr;
        c->dpi = DpiOf(h);
        c->font      = MakeFont(13, false, c->dpi);
        c->fontSmall = MakeFont(12, false, c->dpi);
        c->editBrush = ::CreateSolidBrush(c->theme.fieldBg);
        ::SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(c));

        c->edit = ::CreateWindowExW(0, L"EDIT", L"1.00",
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT,
                                    0, 0, 10, 10, h,
                                    reinterpret_cast<HMENU>(static_cast<LONG_PTR>(kIdTolEdit)),
                                    cs->hInstance, nullptr);
        if (c->edit) {
            ::SendMessageW(c->edit, WM_SETFONT, reinterpret_cast<WPARAM>(c->font), TRUE);
            ::SendMessageW(c->edit, EM_SETLIMITTEXT, 12, 0);
            ::SetWindowSubclass(c->edit, EditSub, 1, reinterpret_cast<DWORD_PTR>(c));
        }
        return 0;
    }

    case WM_DESTROY:
        if (c) {
            if (c->edit) {
                ::RemoveWindowSubclass(c->edit, EditSub, 1);
                c->edit = nullptr;
            }
            if (c->font)      ::DeleteObject(c->font);
            if (c->fontSmall) ::DeleteObject(c->fontSmall);
            if (c->editBrush) ::DeleteObject(c->editBrush);
            ::SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            delete c;
        }
        return 0;

    case WM_SIZE:
        if (c) {
            Layout(c, LOWORD(lp), HIWORD(lp));
            if (c->edit) {
                RECT r = c->editRc;
                ::InflateRect(&r, -Scale(5, c->dpi), -Scale(4, c->dpi));
                ::MoveWindow(c->edit, r.left, r.top,
                             r.right - r.left, r.bottom - r.top, TRUE);
            }
            ::InvalidateRect(h, nullptr, FALSE);
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;   // 全部在 WM_PAINT 里双缓冲画，避免闪

    case WM_PRINTCLIENT: {
        // 自测工具用：把内容画到指定 DC（test/panel_preview 截图看版式）
        if (!c) break;
        RECT rc;
        ::GetClientRect(h, &rc);
        Draw(c, reinterpret_cast<HDC>(wp), rc.right, rc.bottom);
        return 0;
    }

    case WM_PAINT: {
        if (!c) break;

        PAINTSTRUCT ps;
        HDC dc = ::BeginPaint(h, &ps);

        RECT rc;
        ::GetClientRect(h, &rc);
        const int w = rc.right - rc.left;
        const int hh = rc.bottom - rc.top;

        HDC mem = ::CreateCompatibleDC(dc);
        HBITMAP bmp = ::CreateCompatibleBitmap(dc, w, hh);
        HGDIOBJ oldBmp = ::SelectObject(mem, bmp);

        Draw(c, mem, w, hh);

        ::BitBlt(dc, 0, 0, w, hh, mem, 0, 0, SRCCOPY);
        ::SelectObject(mem, oldBmp);
        ::DeleteObject(bmp);
        ::DeleteDC(mem);

        ::EndPaint(h, &ps);
        return 0;
    }

    case WM_MOUSEMOVE:
        if (c) {
            if (!c->tracking) {
                TRACKMOUSEEVENT tme = { sizeof(tme) };
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = h;
                ::TrackMouseEvent(&tme);
                c->tracking = true;
            }
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            const int a = HitTest(c, pt);
            if (a != c->hover) {
                c->hover = a;
                ::InvalidateRect(h, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (c) {
            c->tracking = false;
            if (c->hover != kActionNone) {
                c->hover = kActionNone;
                ::InvalidateRect(h, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (c) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            const int a = HitTest(c, pt);
            if (a != kActionNone) {
                c->pressed = a;
                ::SetCapture(h);
                ::InvalidateRect(h, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (c) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            const int a = HitTest(c, pt);
            const int p = c->pressed;
            c->pressed = kActionNone;
            if (::GetCapture() == h) ::ReleaseCapture();

            if (p != kActionNone && p == a) {
                if (p == kActionUnit) {
                    c->state.unit = (c->state.unit == 0) ? 1 : 0;
                    Notify(c, kActionUnit);
                } else if (p == kActionToggleSameLayer || p == kActionToggleSelect ||
                           p == kActionToggleReport    || p == kActionToggleGuides) {
                    Toggle(c, p);
                    Notify(c, p);
                } else if (p == kActionGroup) {
                    if (CommitTolerance(c)) Notify(c, kActionTolerance);
                    Notify(c, kActionGroup);
                } else {
                    Notify(c, p);
                }
            }
            ::InvalidateRect(h, nullptr, FALSE);
        }
        return 0;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        if (!c) break;
        HDC dc = reinterpret_cast<HDC>(wp);
        ::SetTextColor(dc, c->theme.fieldText);
        ::SetBkColor(dc, c->theme.fieldBg);
        if (!c->editBrush) c->editBrush = ::CreateSolidBrush(c->theme.fieldBg);
        return reinterpret_cast<LRESULT>(c->editBrush);
    }

    case WM_SETFOCUS:
        if (c && c->edit) ::SetFocus(c->edit);
        return 0;

    default:
        break;
    }

    return ::DefWindowProcW(h, msg, wp, lp);
}

Ctx* CtxOf(HWND h) { return reinterpret_cast<Ctx*>(::GetWindowLongPtrW(h, GWLP_USERDATA)); }

} // namespace

//------------------------------ 对外接口 ------------------------------------

bool RegisterClass(HINSTANCE inst)
{
    static bool done = false;
    if (done) return true;

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = ContentProc;
    wc.hInstance     = inst;
    wc.hCursor       = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));   // IDC_ARROW
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;

    if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    done = true;
    return true;
}

HWND Create(HINSTANCE inst, HWND parent, int x, int y, int w, int h,
            const Theme& theme, ActionFn fn, void* userData)
{
    if (!inst) inst = reinterpret_cast<HINSTANCE>(::GetWindowLongPtrW(parent, GWLP_HINSTANCE));
    if (!RegisterClass(inst)) return nullptr;

    HWND hwnd = ::CreateWindowExW(0, kClassName, L"",
                                 WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                                 x, y, w, h, parent, nullptr, inst,
                                 reinterpret_cast<void*>(fn));
    if (!hwnd) return nullptr;

    Ctx* c = CtxOf(hwnd);
    if (c) {
        c->ud = userData;
        SetTheme(hwnd, theme);      // 顺带把手柄刷子换成主题色
    }
    return hwnd;
}

void SetState(HWND h, const State& state)
{
    Ctx* c = CtxOf(h);
    if (!c) return;
    const double old = c->state.tolerance;
    c->state = state;
    if (c->edit && state.tolerance != old) PutTolerance(c, state.tolerance);
    ::InvalidateRect(h, nullptr, FALSE);
}

void SetStatus(HWND h, const std::wstring& text)
{
    Ctx* c = CtxOf(h);
    if (!c) return;
    c->state.status = text;
    if (c->statusRc.bottom > c->statusRc.top)
        ::InvalidateRect(h, &c->statusRc, FALSE);
    else
        ::InvalidateRect(h, nullptr, FALSE);
}

void SetTheme(HWND h, const Theme& theme)
{
    Ctx* c = CtxOf(h);
    if (!c) return;
    c->theme = theme;
    if (c->editBrush) {
        ::DeleteObject(c->editBrush);
        c->editBrush = ::CreateSolidBrush(theme.fieldBg);
    }
    ::InvalidateRect(h, nullptr, TRUE);
}

State GetState(HWND h)
{
    Ctx* c = CtxOf(h);
    if (!c) return State();

    double v = 0.0;
    if (CheckTolerance(EditText(c->edit), &v)) c->state.tolerance = v;
    return c->state;
}

RECT GetWidgetRect(HWND h, int action)
{
    RECT empty = { 0, 0, 0, 0 };
    Ctx* c = CtxOf(h);
    if (!c) return empty;

    for (const Widget& w : c->widgets) {
        if (w.action == action) return w.rc;
    }
    return empty;
}

} // namespace sgui
