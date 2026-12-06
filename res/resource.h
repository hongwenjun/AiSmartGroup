//----------------------------------------------------------------------------
// resource.h -- 资源 ID
// 注意：SG_IDD_OPTIONS 的值必须和 src/Plugin.h 里的宏一致
//----------------------------------------------------------------------------
#ifndef SG_RESOURCE_H
#define SG_RESOURCE_H

#define SG_IDD_OPTIONS        101

// 静态控件的 ID（windows.h 里没有，MFC 的 afxres.h 才有）
#ifndef IDC_STATIC
#define IDC_STATIC            (-1)
#endif

#define IDC_EDIT_TOL          1001
#define IDC_COMBO_UNIT        1002
#define IDC_CHK_SAMELAYER     1003
#define IDC_CHK_SELECT        1004
#define IDC_CHK_REPORT        1005

#endif // SG_RESOURCE_H
