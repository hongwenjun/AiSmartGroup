//----------------------------------------------------------------------------
// resource.h -- 资源 ID
// 注意：SG_IDD_OPTIONS 的值必须和 src/Plugin.h 里的宏一致
//----------------------------------------------------------------------------
#ifndef SG_RESOURCE_H
#define SG_RESOURCE_H

#define SG_IDD_OPTIONS        101
#define SG_IDD_MERGE          102    // 多图层“要不要合并到同一层”确认框

// 静态控件的 ID（windows.h 里没有，MFC 的 afxres.h 才有）
#ifndef IDC_STATIC
#define IDC_STATIC            (-1)
#endif

#define IDC_EDIT_TOL          1001
#define IDC_COMBO_UNIT        1002
#define IDC_CHK_REPORT        1005
#define IDC_CHK_GUIDES        1006   // 辅助线（含物件转成的辅助线）计入外框
#define IDC_AUTHOR            1007   // 对话框底部的作者信息（只显示，不处理）
#define IDC_COMBO_MULTILAYER  1008   // 多图层策略（询问 / 总是合并 / 按层分组）

// 多图层确认框
#define IDC_MERGE_TEXT        1101
#define IDC_CHK_MERGE_NOASK   1102   // 不再询问
#define IDC_BTN_MERGE         1103   // 合并后分组
#define IDC_BTN_SPLIT         1104   // 按图层分别分组

#endif // SG_RESOURCE_H
