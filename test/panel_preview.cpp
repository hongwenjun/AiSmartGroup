//----------------------------------------------------------------------------
// panel_preview.cpp -- 面板内容区的离线预览工具
//
// 把 PanelUI 的内容窗口渲染成 BMP，不用装进 Illustrator 就能看版式：
//     cl /utf-8 panel_preview.cpp ..\src\PanelUI.cpp user32.lib gdi32.lib comctl32.lib
//     panel_preview.exe
// 输出当前目录下的 panel_dark.bmp / panel_light.bmp。
//
// 说明：这只是自测工具，不参与 aip 的构建。
//----------------------------------------------------------------------------
#include "../src/PanelUI.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

bool SaveBmp(const wchar_t* path, HDC srcDC, int w, int h)
{
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;          // 顶向下
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    const size_t bytes = static_cast<size_t>(w) * h * 4;
    void* bits = nullptr;
    HDC dc = ::GetDC(nullptr);
    HBITMAP bmp = ::CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ::ReleaseDC(nullptr, dc);
    if (!bmp || !bits) return false;

    HDC mem = ::CreateCompatibleDC(nullptr);
    HGDIOBJ old = ::SelectObject(mem, bmp);
    ::BitBlt(mem, 0, 0, w, h, srcDC, 0, 0, SRCCOPY);
    ::SelectObject(mem, old);
    ::DeleteDC(mem);

    BITMAPFILEHEADER fh = {};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(bytes);

    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"wb") != 0 || !f) {
        ::DeleteObject(bmp);
        return false;
    }
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&bmi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
    fwrite(bits, 1, bytes, f);
    fclose(f);

    ::DeleteObject(bmp);
    return true;
}

LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return ::DefWindowProcW(h, m, w, l);
}

//------------------------------ 交互自测 ------------------------------------
// 面板在 Illustrator 里跑不起来的时候，至少能确认"点哪个、改哪个值"是对的。

int  g_fail = 0;
int  g_lastAction = 0;
int  g_actionCount = 0;

void OnAction(int action, void* /*ud*/)
{
    g_lastAction = action;
    ++g_actionCount;
}

void Expect(const char* name, bool ok)
{
    if (!ok) ++g_fail;
    std::printf("  %-46s %s\n", name, ok ? "OK" : "<-- FAIL");
}

void ClickAt(HWND h, POINT p)
{
    ::SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y));
    ::SendMessageW(h, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y));
}

POINT CenterOf(RECT r)
{
    POINT p = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    return p;
}

void InteractionTest()
{
    std::printf("\n== 面板交互自测 (244x204) ==\n");

    HINSTANCE inst = ::GetModuleHandleW(nullptr);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc   = HostProc;
    wc.hInstance     = inst;
    wc.lpszClassName = L"SGPreviewHost";
    ::RegisterClassExW(&wc);

    HWND host = ::CreateWindowExW(WS_EX_TOOLWINDOW, L"SGPreviewHost", L"host",
                                  WS_POPUP | WS_VISIBLE, 60, 60, 244, 204,
                                  nullptr, nullptr, inst, nullptr);
    HWND c = sgui::Create(inst, host, 0, 0, 244, 204, sgui::Theme(), &OnAction, nullptr);
    if (!c) { std::printf("  content create FAILED\n"); ++g_fail; ::DestroyWindow(host); return; }

    sgui::State st;
    st.tolerance = 1.5;
    st.includeGuides = true;
    st.unit = 0;
    sgui::SetState(c, st);
    ::SendMessageW(c, WM_SIZE, 0, MAKELPARAM(244, 204));

    // 1) 勾选框：辅助线计入外框
    g_lastAction = 0;
    ClickAt(c, CenterOf(sgui::GetWidgetRect(c, sgui::kActionToggleGuides)));
    sgui::State s1 = sgui::GetState(c);
    Expect("click 辅助线 checkbox -> state off",
           s1.includeGuides == false && g_lastAction == sgui::kActionToggleGuides);

    // 2) 单位切换
    g_lastAction = 0;
    ClickAt(c, CenterOf(sgui::GetWidgetRect(c, sgui::kActionUnit)));
    sgui::State s2 = sgui::GetState(c);
    Expect("click mm -> pt", s2.unit == 1 && g_lastAction == sgui::kActionUnit);

    // 3) 主按钮
    g_lastAction = 0;
    ClickAt(c, CenterOf(sgui::GetWidgetRect(c, sgui::kActionGroup)));
    Expect("click 智能群组 -> kActionGroup", g_lastAction == sgui::kActionGroup);

    // 4) 输入框里敲回车：容差要收进去并触发执行
    HWND edit = ::GetWindow(c, GW_CHILD);
    Expect("edit control exists", edit != nullptr);
    if (edit) {
        g_lastAction = 0;
        ::SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"3.5"));
        ::SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
        sgui::State s3 = sgui::GetState(c);
        Expect("Enter parses 3.5 and runs",
               std::abs(s3.tolerance - 3.5) < 1e-9 && g_lastAction == sgui::kActionGroup);

        // 5) 非法输入：回车后应还原成上一个有效值，不崩
        g_lastAction = 0;
        ::SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"abc"));
        ::SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
        sgui::State s4 = sgui::GetState(c);
        Expect("bad input keeps last valid tolerance",
               std::abs(s4.tolerance - 3.5) < 1e-9);
    }

    ::DestroyWindow(c);
    ::DestroyWindow(host);
}

void Pump(int ms)
{
    MSG msg;
    const DWORD until = ::GetTickCount() + ms;
    while (::GetTickCount() < until) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(5);
    }
}

void Render(const wchar_t* file, const sgui::Theme& theme, const sgui::State& st,
            int w, int h)
{
    HINSTANCE inst = ::GetModuleHandleW(nullptr);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc   = HostProc;
    wc.hInstance     = inst;
    wc.lpszClassName = L"SGPreviewHost";
    ::RegisterClassExW(&wc);

    HWND host = ::CreateWindowExW(WS_EX_TOOLWINDOW, L"SGPreviewHost", L"host",
                                  WS_POPUP | WS_VISIBLE,
                                  40, 40, w, h,
                                  nullptr, nullptr, inst, nullptr);
    if (!host) return;

    HWND content = sgui::Create(inst, host, 0, 0, w, h, theme, nullptr, nullptr);
    if (!content) {
        ::DestroyWindow(host);
        return;
    }
    sgui::SetState(content, st);
    Pump(150);

    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    HBITMAP bmp = ::CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = ::SelectObject(mem, bmp);

    HBRUSH bg = ::CreateSolidBrush(theme.bg);
    RECT all = { 0, 0, w, h };
    ::FillRect(mem, &all, bg);
    ::DeleteObject(bg);

    // 先走 PrintWindow（能连 EDIT 子窗口一起拍到），失败再退回 WM_PRINT
    BOOL ok = ::PrintWindow(content, mem, 0x00000002 /* PW_RENDERFULLCONTENT */);
    if (!ok) {
        ::SendMessageW(content, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                       PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND);
    }

    if (SaveBmp(file, mem, w, h))
        wprintf(L"saved %ls  (%dx%d)%s\n", file, w, h, ok ? L"" : L"  [WM_PRINT fallback]");
    else
        wprintf(L"FAILED %ls\n", file);

    ::SelectObject(mem, old);
    ::DeleteObject(bmp);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);

    ::DestroyWindow(content);
    ::DestroyWindow(host);
}

} // namespace

int wmain()
{
    sgui::State st;
    st.tolerance = 2.5;
    st.unit      = 0;
    st.status    = L"12 个对象 → 3 组 · 2 个单独\n容差 2.50 mm · 辅助线 4 · 6.3 ms";

    sgui::Theme dark;                       // 默认就是深色
    Render(L"panel_dark.bmp", dark, st, 244, 204);

    sgui::Theme light;
    light.dark      = false;
    light.bg        = RGB(242, 242, 242);
    light.text      = RGB(32, 32, 32);
    light.textDim   = RGB(110, 110, 110);
    light.border    = RGB(198, 198, 198);
    light.fieldBg   = RGB(255, 255, 255);
    light.fieldText = RGB(20, 20, 20);
    Render(L"panel_light.bmp", light, st, 244, 204);
    Render(L"panel_min.bmp",   dark,  st, 244, 188);   // 最小高度：确认不裁切

    InteractionTest();

    std::printf(g_fail == 0 ? "\n全部通过\n" : "\n有 %d 项失败\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
