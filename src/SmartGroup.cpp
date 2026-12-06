//----------------------------------------------------------------------------
// SmartGroup.cpp -- 智能群组主命令
//
// 流程（与 CorelDRAW 版 Box_AutoGroup 一一对应）：
//   1. 取当前选择，剔除“父级也在选择里”的对象（避免拆散已有群组）
//   2. 取每个对象的外框（GetArtBounds，等价于 CDR 的 GET_BOUNDING_BOX）
//   3. 按容差扩张/收缩外框（对应 expand_bounding_boxes）
//   4. Union-Find + 扫描线聚类（对应 isOverlapped + unionSet）
//   5. 每组建一个 kGroupArt，把成员按原来的前后顺序依次移进去
//   6. 恢复选择、写撤销文本、汇报统计
//----------------------------------------------------------------------------
#include "Plugin.h"
#include "Suites.h"
#include "Commands.h"
#include "Algo.h"
#include "OptionsDialog.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <unordered_set>

//----------------------------------------------------------------------------
// 提示框
//----------------------------------------------------------------------------
void SGSayf(const wchar_t* fmt, ...)
{
    wchar_t buf[1024] = { 0 };
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    ::MessageBoxW(SGMainWindow(), buf, L"智能群组  " SG_PLUGIN_VERSION,
                  MB_OK | MB_ICONINFORMATION);
}

namespace {

void SGSetUndoText(const char* utf8)
{
    if (sAIUndo)
        sAIUndo->SetUndoTextUS(SGText(utf8), SGText(utf8));
}

// 祖先里是否有被选中的对象
bool SGHasSelectedAncestor(AIArtHandle art,
                           const std::unordered_set<AIArtHandle>& lookup)
{
    AIArtHandle parent = nullptr;
    if (!sAIArt || sAIArt->GetArtParent(art, &parent) != kNoErr || !parent)
        return false;

    int guard = 0;
    while (parent && guard++ < 4096) {
        if (lookup.find(parent) != lookup.end()) return true;
        AIArtHandle up = nullptr;
        if (sAIArt->GetArtParent(parent, &up) != kNoErr) break;
        parent = up;
    }
    return false;
}

// 取当前选择。
// items       : 参与分组的顶层对象（文档顺序 = 由下到上）
// allSelected : 选择集里的全部对象（含群组内部子对象），用于最后清理选择状态
ASErr SGCollectSelection(std::vector<AIArtHandle>& items,
                         std::vector<AIArtHandle>& allSelected)
{
    items.clear();
    allSelected.clear();
    if (!sAIArtSet) return kNoErr;

    AIArtSet set = nullptr;
    ASErr err = sAIArtSet->NewArtSet(&set);
    if (err != kNoErr || !set) return err;

    err = sAIArtSet->SelectedArtSet(set);
    size_t count = 0;
    if (err == kNoErr) err = sAIArtSet->CountArtSet(set, &count);

    if (err == kNoErr) {
        for (size_t i = 0; i < count; ++i) {
            AIArtHandle a = nullptr;
            if (sAIArtSet->IndexArtSet(set, i, &a) == kNoErr && a)
                allSelected.push_back(a);
        }
        const std::unordered_set<AIArtHandle> lookup(allSelected.begin(), allSelected.end());
        for (AIArtHandle a : allSelected) {
            if (!SGHasSelectedAncestor(a, lookup))
                items.push_back(a);
        }
    }

    sAIArtSet->DisposeArtSet(&set);
    return err;
}

// 取外框（AI 坐标：Y 向上，单位 pt）
bool SGGetArtRect(AIArtHandle art, sg::Rect& r)
{
    if (!sAIArt) return false;

    AIRealRect b;
    b.left = b.top = b.right = b.bottom = 0.0;
    if (sAIArt->GetArtBounds(art, &b) != kNoErr) return false;

    r.left   = b.left;
    r.right  = b.right;
    r.bottom = b.bottom;
    r.top    = b.top;
    sg::Normalize(r);
    return true;
}

// 把 selection 恢复成 results
void SGSetResultSelection(const std::vector<AIArtHandle>& allSelected,
                          const std::vector<AIArtHandle>& results,
                          bool selectResult)
{
    if (!selectResult || !sAIArt) return;

    for (AIArtHandle a : allSelected) {
        sAIArt->SetArtUserAttr(a, kArtSelected, 0);
    }
    for (AIArtHandle a : results) {
        sAIArt->SetArtUserAttr(a, kArtSelected, kArtSelected);
    }
    if (sAIDocument) sAIDocument->SyncDocument();
}

// 在 parent 里画一个矩形路径
AIArtHandle SGCreateRectArt(AIArtHandle parent, const sg::Rect& r)
{
    if (!sAIArt || !sAIPath) return nullptr;

    AIArtHandle path = nullptr;
    if (sAIArt->NewArt(kPathArt, kPlaceInsideOnTop, parent, &path) != kNoErr || !path)
        return nullptr;

    const AIRealPoint pts[4] = {
        { r.left,  r.bottom },
        { r.right, r.bottom },
        { r.right, r.top    },
        { r.left,  r.top    }
    };

    AIPathSegment seg[4];
    for (int i = 0; i < 4; ++i) {
        seg[i].p      = pts[i];
        seg[i].in     = pts[i];
        seg[i].out    = pts[i];
        seg[i].corner = true;
    }

    if (sAIPath->SetPathSegmentCount(path, 4) != kNoErr) return path;
    if (sAIPath->SetPathSegments(path, 0, 4, seg) != kNoErr) return path;
    sAIPath->SetPathClosed(path, true);
    return path;
}

} // namespace

//----------------------------------------------------------------------------
// 智能群组
//----------------------------------------------------------------------------
ASErr SGCmdSmartGroup(bool showDialog)
{
    if (!sAIArt || !sAIArtSet) return kNoErr;

    if (showDialog) {
        if (!SGShowOptionsDialog(gOptions)) return kNoErr;   // 用户取消
        SGOptionsSave();
    }

    std::vector<AIArtHandle> selected, allSelected;
    ASErr err = SGCollectSelection(selected, allSelected);
    if (err != kNoErr) {
        SGSayf(L"读取选择失败（错误码 %d）。", (int)err);
        return err;
    }

    if (selected.size() < 2) {
        SGSayf(L"智能群组至少需要 2 个对象，当前选中 %d 个。\n\n"
               L"提示：如果在群组内部操作，请先选中外层群组；\n"
               L"或双击进入隔离模式后框选。",
               (int)selected.size());
        return kNoErr;
    }

    // ---- 1. 外框 ----
    std::vector<AIArtHandle> items;
    std::vector<sg::Rect>    rects;
    items.reserve(selected.size());
    rects.reserve(selected.size());

    for (AIArtHandle a : selected) {
        sg::Rect r;
        if (!SGGetArtRect(a, r)) continue;
        if (sg::Width(r) <= 0.0 && sg::Height(r) <= 0.0) continue;  // 空群组 / 单点对象
        items.push_back(a);
        rects.push_back(r);
    }

    if (items.size() < 2) {
        SGSayf(L"有效对象不足 2 个（可能选到了空群组或单点对象）。");
        return kNoErr;
    }

    const double tolerance = gOptions.ToleranceInPoints();
    const auto   tStart    = std::chrono::high_resolution_clock::now();

    // ---- 2. 聚类 ----
    sg::ClusterStats stats;
    std::vector<std::vector<int>> clusters;

    if (gOptions.sameLayer) {
        std::map<AILayerHandle, std::vector<int>> byLayer;
        for (size_t i = 0; i < items.size(); ++i) {
            AILayerHandle layer = nullptr;
            if (sAIArt->GetLayerOfArt(items[i], &layer) != kNoErr) layer = nullptr;
            byLayer[layer].push_back(static_cast<int>(i));
        }
        for (auto& kv : byLayer) {
            std::vector<std::vector<int>> part =
                sg::ClusterSubset(rects, kv.second, tolerance, &stats);
            clusters.insert(clusters.end(), part.begin(), part.end());
        }
    } else {
        clusters = sg::ClusterRects(rects, tolerance, &stats);
    }

    const auto tClustered = std::chrono::high_resolution_clock::now();

    // ---- 3. 建组 ----
    SGSetUndoText("智能群组");

    std::vector<AIArtHandle> results;
    results.reserve(clusters.size());
    int groupCount = 0;

    for (const auto& cluster : clusters) {
        if (cluster.size() < 2) {          // 单独一个对象，不建组
            results.push_back(items[cluster.front()]);
            continue;
        }

        // 在当前层最下面那个对象的上方建组，保证组的位置正确
        AIArtHandle group = nullptr;
        if (sAIArt->NewArt(kGroupArt, kPlaceAbove, items[cluster.front()], &group) != kNoErr
            || !group) {
            for (int idx : cluster) results.push_back(items[idx]);
            continue;
        }

        // 按文档顺序（由下到上）依次放到组内最上层，保持原有前后关系
        for (int idx : cluster) {
            sAIArt->ReorderArt(items[idx], kPlaceInsideOnTop, group);
        }
        results.push_back(group);
        ++groupCount;
    }

    // ---- 4. 收尾 ----
    SGSetResultSelection(allSelected, results, gOptions.selectResult);
    if (sAIDocument) sAIDocument->RedrawDocument();

    const auto tEnd = std::chrono::high_resolution_clock::now();
    const double msCluster = std::chrono::duration<double, std::milli>(tClustered - tStart).count();
    const double msTotal   = std::chrono::duration<double, std::milli>(tEnd - tStart).count();

    if (gOptions.showReport) {
        const wchar_t* unitName = (gOptions.unit == 0) ? L"mm" : L"pt";
        if (groupCount == 0) {
            SGSayf(L"共处理 %d 个对象，没有找到互相重叠的对象。\n\n"
                   L"当前容差 %.2f %s。\n"
                   L"如果希望把“靠得比较近”的对象也并成一组，请把容差调大（例如 1~3 mm）。",
                   (int)items.size(), gOptions.tolerance, unitName);
        } else {
            SGSayf(L"处理对象：%d 个\n"
                   L"生成群组：%d 组（另有 %d 个对象单独保留）\n"
                   L"容差：%.2f %s（= %.2f pt）\n"
                   L"碰撞检测：%lld 对象对，合并 %lld 次\n"
                   L"耗时：聚类 %.1f ms，总计 %.1f ms",
                   (int)items.size(), groupCount,
                   (int)items.size() - groupCount,
                   gOptions.tolerance, unitName, tolerance,
                   stats.pairTests, stats.unions,
                   msCluster, msTotal);
        }
    }

    return kNoErr;
}

//----------------------------------------------------------------------------
// 预览容差框：每个对象外框按容差扩张后画成描边矩形
// 用途：直观看到“谁和谁会因为容差而被并在一起”
//----------------------------------------------------------------------------
ASErr SGCmdPreviewBoxes()
{
    if (!sAIArt || !sAIPath) return kNoErr;

    std::vector<AIArtHandle> selected, allSelected;
    ASErr err = SGCollectSelection(selected, allSelected);
    if (err != kNoErr) return err;
    if (selected.empty()) {
        SGSayf(L"请先选中要预览的对象。");
        return kNoErr;
    }

    const double tolerance = gOptions.ToleranceInPoints();

    SGSetUndoText("预览容差框");

    AIArtHandle boxGroup = nullptr;
    if (sAIArt->NewArt(kGroupArt, kPlaceAboveAll, nullptr, &boxGroup) != kNoErr || !boxGroup) {
        SGSayf(L"无法创建辅助图形。");
        return kNoErr;
    }

    // 用当前描边样式：无填充 + 细描边
    // GetCurrentPathStyle 在真 SDK 里是 4 个参数（styleMap / 高级描边参数 / 是否有高级填充）
    AIPathStyle style;
    AIPathStyleMap styleMap;
    AIDictionaryRef advStrokeParams = nullptr;
    AIBoolean hasAdvFill = false;
    bool hasStyle = false;
    if (sAIPathStyle &&
        sAIPathStyle->GetCurrentPathStyle(&style, &styleMap, &advStrokeParams,
                                          &hasAdvFill) == kNoErr) {
        style.fillPaint   = false;
        style.strokePaint = true;
        style.stroke.width = 0.5;
        hasStyle = true;
    }

    int made = 0;
    for (AIArtHandle art : selected) {
        sg::Rect r;
        if (!SGGetArtRect(art, r)) continue;

        sg::Expand(r, tolerance);
        sg::Normalize(r);

        AIArtHandle path = SGCreateRectArt(boxGroup, r);
        if (!path) continue;
        if (hasStyle) sAIPathStyle->SetPathStyle(path, &style);
        ++made;
    }

    if (made == 0) {
        sAIArt->DisposeArt(boxGroup);
        SGSayf(L"没有可预览的对象。");
        return kNoErr;
    }

    // 选中辅助图形，方便用户直接删掉
    for (AIArtHandle a : allSelected) sAIArt->SetArtUserAttr(a, kArtSelected, 0);
    sAIArt->SetArtUserAttr(boxGroup, kArtSelected, kArtSelected);
    if (sAIDocument) { sAIDocument->SyncDocument(); sAIDocument->RedrawDocument(); }

    SGSayf(L"已生成 %d 个容差框（容差 %.2f %s）。\n"
           L"这些是普通图形，看完直接按 Delete 删除即可。",
           made, gOptions.tolerance, (gOptions.unit == 0) ? L"mm" : L"pt");
    return kNoErr;
}

//----------------------------------------------------------------------------
// 关于
//----------------------------------------------------------------------------
ASErr SGCmdAbout()
{
    ::MessageBoxW(SGMainWindow(),
        L"AI Smart Group  " SG_PLUGIN_VERSION L"\n\n"
        L"按外框重叠关系自动群组对象。算法为 Union-Find（并查集）\n"
        L"合并相交的 AABB，并用扫描线剪枝把两两比较降到接近 O(n log n)。\n\n"
        L"适用：Adobe Illustrator 2023 (27.x) / 64 位 AIP\n"
        L"参数会记录在 HKEY_CURRENT_USER\\Software\\AI Smart Group",
        L"关于 智能群组", MB_OK | MB_ICONINFORMATION);
    return kNoErr;
}
