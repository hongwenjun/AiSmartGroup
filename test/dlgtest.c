// 只用 Win32 把 aip 里的对话框资源建出来，量一下控件位置，确认布局没崩。
#include <windows.h>
#include <stdio.h>

static void Dump(HWND dlg, int id, const char* name)
{
    HWND h = GetDlgItem(dlg, id);
    if (!h) { printf("  %-12s MISSING\n", name); return; }
    RECT r; GetWindowRect(h, &r);
    POINT p1 = { r.left, r.top }, p2 = { r.right, r.bottom };
    ScreenToClient(dlg, &p1); ScreenToClient(dlg, &p2);

    wchar_t text[256] = { 0 };
    GetWindowTextW(h, text, 256);
    char utf8[1024] = { 0 };
    WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8), NULL, NULL);

    printf("  %-12s x=%-4ld y=%-4ld w=%-4ld h=%-3ld  \"%s\"\n", name,
           p1.x, p1.y, p2.x - p1.x, p2.y - p1.y, utf8);
}

int main(int argc, char** argv)
{
    if (argc < 2) { printf("usage: dlgtest <aip>\n"); return 1; }

    HMODULE m = LoadLibraryA(argv[1]);
    if (!m) { printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }

    HRSRC res = FindResourceA(m, MAKEINTRESOURCEA(101), (LPCSTR)RT_DIALOG);
    if (!res) { printf("RT_DIALOG 101 not found\n"); return 1; }

    HGLOBAL g = LoadResource(m, res);
    void* data = LockResource(g);
    const DWORD size = SizeofResource(m, res);
    printf("dialog resource: %lu bytes\n", (unsigned long)size);

    // 插件里用的是 DialogBoxParamW，这里照同样方式（W 版）建，能看出中文有没有乱码
    HWND dlg = CreateDialogIndirectParamW(GetModuleHandleA(NULL),
                                          (LPCDLGTEMPLATEW)data, NULL, NULL, 0);
    if (!dlg) { printf("CreateDialogIndirectParam failed: %lu\n", GetLastError()); return 1; }

    SetConsoleOutputCP(65001);

    RECT rc; GetClientRect(dlg, &rc);
    printf("dialog client: %ld x %ld\n", rc.right - rc.left, rc.bottom - rc.top);

    Dump(dlg, 1001, "TOL_EDIT");
    Dump(dlg, 1002, "UNIT_COMBO");
    Dump(dlg, 1003, "CHK_SAMELAYER");
    Dump(dlg, 1004, "CHK_SELECT");
    Dump(dlg, 1005, "CHK_REPORT");
    Dump(dlg, 1006, "CHK_GUIDES");
    Dump(dlg, 1007, "AUTHOR");
    Dump(dlg, IDOK,   "IDOK");
    Dump(dlg, IDCANCEL, "IDCANCEL");

    wchar_t cap[256] = { 0 };
    GetWindowTextW(dlg, cap, 256);
    char capu[1024] = { 0 };
    WideCharToMultiByte(CP_UTF8, 0, cap, -1, capu, sizeof(capu), NULL, NULL);
    printf("caption: \"%s\" (len=%d)\n", capu, (int)wcslen(cap));

    DestroyWindow(dlg);
    return 0;
}
