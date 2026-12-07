//----------------------------------------------------------------------------
// OptionsDialog.cpp -- 参数对话框 + 注册表持久化
//
// 用原生 Win32 模态对话框，避免依赖 ADM/AIDialog（不同 SDK 版本差异较大）。
//----------------------------------------------------------------------------
#include "OptionsDialog.h"

#include "../res/resource.h"

#include <cstdlib>
#include <cwchar>
#include <cstdio>

namespace {

const wchar_t* kRegKey = L"Software\\AI Smart Group";

void CenterOnScreen(HWND hDlg)
{
    RECT rcDlg, rcRef;
    ::GetWindowRect(hDlg, &rcDlg);

    HWND parent = ::GetParent(hDlg);
    if (parent && ::GetWindowRect(parent, &rcRef)) {
        // 相对 AI 主窗口居中（略偏上，视觉更舒服）
    } else {
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcRef, 0);
    }

    const int w = rcDlg.right - rcDlg.left;
    const int h = rcDlg.bottom - rcDlg.top;
    const int x = rcRef.left + ((rcRef.right - rcRef.left) - w) / 2;
    const int y = rcRef.top + ((rcRef.bottom - rcRef.top) - h) / 3;
    ::SetWindowPos(hDlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

void FillControls(HWND hDlg, const SGOptions& o)
{
    wchar_t buf[64] = { 0 };
    swprintf_s(buf, L"%.2f", o.tolerance);
    ::SetDlgItemTextW(hDlg, IDC_EDIT_TOL, buf);

    HWND combo = ::GetDlgItem(hDlg, IDC_COMBO_UNIT);
    ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"毫米 (mm)"));
    ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"磅 (pt)"));
    ::SendMessageW(combo, CB_SETCURSEL, (o.unit == 1) ? 1 : 0, 0);

    // 多图层策略：0 询问 / 1 总是合并 / 2 按图层分组
    HWND multi = ::GetDlgItem(hDlg, IDC_COMBO_MULTILAYER);
    ::SendMessageW(multi, CB_RESETCONTENT, 0, 0);
    ::SendMessageW(multi, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"先询问（推荐）"));
    ::SendMessageW(multi, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"总是合并到最上层"));
    ::SendMessageW(multi, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"按图层分别分组"));
    const int sel = (o.mergeLayers >= 1 && o.mergeLayers <= 2) ? o.mergeLayers : 0;
    ::SendMessageW(multi, CB_SETCURSEL, sel, 0);

    ::CheckDlgButton(hDlg, IDC_CHK_REPORT,    o.showReport   ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(hDlg, IDC_CHK_GUIDES,    o.includeGuides ? BST_CHECKED : BST_UNCHECKED);
}

INT_PTR CALLBACK OptionsDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp)
{
    SGOptions* opt = reinterpret_cast<SGOptions*>(
        ::GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG: {
        opt = reinterpret_cast<SGOptions*>(lp);
        ::SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(opt));
        if (opt) FillControls(hDlg, *opt);
        CenterOnScreen(hDlg);

        HWND edit = ::GetDlgItem(hDlg, IDC_EDIT_TOL);
        ::SetFocus(edit);
        ::SendMessageW(edit, EM_SETSEL, 0, -1);
        return FALSE;   // 焦点已自己处理
    }

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: {
            if (!opt) { ::EndDialog(hDlg, IDCANCEL); return TRUE; }

            wchar_t buf[64] = { 0 };
            ::GetDlgItemTextW(hDlg, IDC_EDIT_TOL, buf, _countof(buf));

            wchar_t* end = nullptr;
            const double v = wcstod(buf, &end);
            if (end == buf || v != v || v < -1000.0 || v > 1000.0) {
                ::MessageBoxW(hDlg, L"请输入 -1000 ~ 1000 之间的数字。\n（正数向外扩张，负数向内收缩）",
                              L"容差无效", MB_OK | MB_ICONWARNING);
                HWND edit = ::GetDlgItem(hDlg, IDC_EDIT_TOL);
                ::SetFocus(edit);
                ::SendMessageW(edit, EM_SETSEL, 0, -1);
                return TRUE;
            }

            opt->tolerance = v;
            HWND combo = ::GetDlgItem(hDlg, IDC_COMBO_UNIT);
            const LRESULT sel = ::SendMessageW(combo, CB_GETCURSEL, 0, 0);
            opt->unit = (sel == 1) ? 1 : 0;

            HWND multi = ::GetDlgItem(hDlg, IDC_COMBO_MULTILAYER);
            const LRESULT msel = ::SendMessageW(multi, CB_GETCURSEL, 0, 0);
            opt->mergeLayers = (msel >= 1 && msel <= 2) ? static_cast<int>(msel) : 0;

            opt->showReport   = (::IsDlgButtonChecked(hDlg, IDC_CHK_REPORT)    == BST_CHECKED);
            opt->includeGuides = (::IsDlgButtonChecked(hDlg, IDC_CHK_GUIDES)   == BST_CHECKED);

            ::EndDialog(hDlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            ::EndDialog(hDlg, IDCANCEL);
            return TRUE;
        default:
            break;
        }
        break;

    case WM_CLOSE:
        ::EndDialog(hDlg, IDCANCEL);
        return TRUE;

    default:
        break;
    }
    return FALSE;
}

//----------------------------------------------------------------------------
// 多图层确认框（v1.2.3）
//
// 为什么单独做一个对话框、而不是 MessageBox：需要「不再询问」这个勾选框。
// 三个按钮分别对应：合并到最上层后分组 / 按图层分别分组 / 取消。
//----------------------------------------------------------------------------
struct MergeAskData {
    const wchar_t* text  = nullptr;
    bool           noAsk = false;
};

INT_PTR CALLBACK MergeDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp)
{
    MergeAskData* st = reinterpret_cast<MergeAskData*>(
        ::GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {
    case WM_INITDIALOG:
        st = reinterpret_cast<MergeAskData*>(lp);
        ::SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        if (st && st->text) ::SetDlgItemTextW(hDlg, IDC_MERGE_TEXT, st->text);
        CenterOnScreen(hDlg);
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BTN_MERGE:
        case IDC_BTN_SPLIT:
            if (st) st->noAsk =
                (::IsDlgButtonChecked(hDlg, IDC_CHK_MERGE_NOASK) == BST_CHECKED);
            ::EndDialog(hDlg, (LOWORD(wp) == IDC_BTN_MERGE) ? 1 : 2);
            return TRUE;
        case IDCANCEL:
            ::EndDialog(hDlg, 0);
            return TRUE;
        default:
            break;
        }
        break;

    case WM_CLOSE:
        ::EndDialog(hDlg, 0);
        return TRUE;

    default:
        break;
    }
    return FALSE;
}

} // namespace

bool SGShowOptionsDialog(SGOptions& opt)
{
    if (!gInstance) return true;   // 极端情况下不阻塞主流程

    const INT_PTR r = ::DialogBoxParamW(gInstance,
                                        MAKEINTRESOURCEW(SG_IDD_OPTIONS),
                                        SGMainWindow(),
                                        OptionsDlgProc,
                                        reinterpret_cast<LPARAM>(&opt));
    return r == IDOK;
}

int SGAskMultiLayerMerge(const wchar_t* message, bool* dontAsk)
{
    if (dontAsk) *dontAsk = false;
    // 没有模块句柄就没法建对话框；此时走“按图层分组”这条安全路径，
    // 免得在不该改结构的时候偷偷改结构。
    if (!gInstance) return 2;

    MergeAskData st;
    st.text  = message;
    st.noAsk = false;

    const INT_PTR r = ::DialogBoxParamW(gInstance,
                                        MAKEINTRESOURCEW(SG_IDD_MERGE),
                                        SGMainWindow(),
                                        MergeDlgProc,
                                        reinterpret_cast<LPARAM>(&st));
    if (dontAsk) *dontAsk = st.noAsk;
    return (r == 1 || r == 2) ? static_cast<int>(r) : 0;
}

//----------------------------------------------------------------------------
// 参数持久化
//----------------------------------------------------------------------------
void SGOptionsLoad()
{
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return;

    DWORD type = 0;

    wchar_t buf[64] = { 0 };
    DWORD cb = sizeof(buf) - sizeof(wchar_t);
    if (::RegQueryValueExW(key, L"Tolerance", nullptr, &type,
                           reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS
        && type == REG_SZ) {
        buf[cb / sizeof(wchar_t)] = L'\0';
        gOptions.tolerance = wcstod(buf, nullptr);
    }

    auto readDword = [&key](const wchar_t* name, DWORD& out) {
        DWORD cb2 = sizeof(out);
        DWORD t2  = 0;
        return ::RegQueryValueExW(key, name, nullptr, &t2,
                                  reinterpret_cast<LPBYTE>(&out), &cb2) == ERROR_SUCCESS;
    };

    DWORD dw = 0;
    if (readDword(L"Unit", dw))         gOptions.unit         = (dw == 1) ? 1 : 0;
    if (readDword(L"ShowReport", dw))   gOptions.showReport   = (dw != 0);
    if (readDword(L"IncludeGuides", dw)) gOptions.includeGuides = (dw != 0);

    // v1.2.7：旧版把 MergeLayers 的默认值 0（每次询问）写进注册表过，
    // 如果直接读回来，升级后仍然会被问一句。所以用一个 OptsVer 标记做迁移：
    // 标记缺失或小于 2 时，注册表里的 0 视为“没设过”，沿用新默认（总是合并）。
    DWORD ver = 0;
    const bool hasVer = readDword(L"OptsVer", ver);
    if (readDword(L"MergeLayers", dw)) {
        const bool askFromOldDefault = (!hasVer || ver < 2) && (dw == 0);
        if (!askFromOldDefault && dw <= 2) gOptions.mergeLayers = static_cast<int>(dw);
    }

    ::RegCloseKey(key);
}

void SGOptionsSave()
{
    HKEY key = nullptr;
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0,
                          KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;

    wchar_t buf[64] = { 0 };
    swprintf_s(buf, L"%.4f", gOptions.tolerance);
    ::RegSetValueExW(key, L"Tolerance", 0, REG_SZ,
                     reinterpret_cast<const BYTE*>(buf),
                     static_cast<DWORD>((wcslen(buf) + 1) * sizeof(wchar_t)));

    auto writeDword = [&key](const wchar_t* name, DWORD v) {
        ::RegSetValueExW(key, name, 0, REG_DWORD,
                         reinterpret_cast<const BYTE*>(&v), sizeof(v));
    };
    writeDword(L"Unit",         static_cast<DWORD>(gOptions.unit));
    writeDword(L"ShowReport",   gOptions.showReport   ? 1u : 0u);
    writeDword(L"IncludeGuides", gOptions.includeGuides ? 1u : 0u);
    writeDword(L"MergeLayers",  static_cast<DWORD>(gOptions.mergeLayers));
    writeDword(L"OptsVer",      2u);      // v1.2.7 的参数布局版本（见 SGOptionsLoad 的迁移）

    ::RegCloseKey(key);
}
