//----------------------------------------------------------------------------
// dlgshot.c -- 临时工具：把 aip 里的对话框资源真建出来、填上样例文字、存成 bmp
//   用法: dlgshot <aip> <dialogId> <out.bmp>
// 只用于人工确认布局（控件有没有重叠 / 中文有没有乱码），不进产物。
//----------------------------------------------------------------------------
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static void SaveBmp(HWND hwnd, const char* path)
{
    RECT rc;
    RECT cr;
    HDC hdc, mem;
    HBITMAP bmp;
    HGDIOBJ old;
    BITMAPINFO bi;
    BITMAPFILEHEADER fh;
    int w, h, stride;
    unsigned char* bits;
    FILE* f;

    GetWindowRect(hwnd, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;

    hdc = GetWindowDC(hwnd);
    mem = CreateCompatibleDC(hdc);
    bmp = CreateCompatibleBitmap(hdc, w, h);
    old = SelectObject(mem, bmp);

    // 先刷成窗口背景，再让系统把窗口内容画一遍
    cr.left = 0; cr.top = 0; cr.right = w; cr.bottom = h;
    FillRect(mem, &cr, (HBRUSH)(COLOR_BTNFACE + 1));
    PrintWindow(hwnd, mem, 0);

    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h;          // 正数 = 下到上，写文件时配合反向行序
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    stride = w * 4;
    bits = (unsigned char*)malloc((size_t)stride * h);
    if (!bits) return;
    GetDIBits(mem, bmp, 0, h, bits, &bi, DIB_RGB_COLORS);

    ZeroMemory(&fh, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + (DWORD)stride * h;

    f = fopen(path, "wb");
    if (f) {
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
        fwrite(bits, (size_t)stride * h, 1, f);
        fclose(f);
        printf("saved %s  (%dx%d)\n", path, w, h);
    }

    free(bits);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(hwnd, hdc);
}

int main(int argc, char** argv)
{
    if (argc < 4) { printf("usage: dlgshot <aip> <dialogId> <out.bmp>\n"); return 1; }
    SetConsoleOutputCP(65001);

    HMODULE m = LoadLibraryA(argv[1]);
    if (!m) { printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }

    const int id = atoi(argv[2]);
    HRSRC res = FindResourceA(m, MAKEINTRESOURCEA(id), (LPCSTR)RT_DIALOG);
    if (!res) { printf("RT_DIALOG %d not found\n", id); return 1; }

    HGLOBAL g = LoadResource(m, res);
    void* data = LockResource(g);

    HWND dlg = CreateDialogIndirectParamW(GetModuleHandleA(NULL),
                                          (LPCDLGTEMPLATEW)data, NULL, NULL, 0);
    if (!dlg) { printf("CreateDialogIndirectParam failed: %lu\n", GetLastError()); return 1; }

    // 确认框的正文是代码填的，这里照同样的口径填一段最长的样例
    if (id == 102) {
        SetDlgItemTextW(dlg, 1101,
            L"选中的 128 个对象分布在 3 个图层里。\n\n"
            L"Illustrator 的群组不能跨图层：跨层挨着的对象如果按图层分别分组，"
            L"永远分不到同一组。\n\n"
            L"要一次分成一组，只能先把它们合并到同一图层：\n"
            L"    目标图层「图层 1」（这些图层里最上面的一层）\n\n"
            L"注意：合并后这些对象会离开原图层（图层级的不透明度/效果不再作用于它们），"
            L"并盖在目标层原有内容之上。整个操作可以一步撤销。\n\n"
            L"（群组内部的对象无法搬动，仍留在原图层）");
    }

    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    Sleep(120);

    SaveBmp(dlg, argv[3]);

    DestroyWindow(dlg);
    return 0;
}
