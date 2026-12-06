//----------------------------------------------------------------------------
// SmartGroup.cpp -- 智能群组主命令 + 诊断日志
//
// 流程（与 CorelDRAW 版 Box_AutoGroup 一一对应）：
//   1. 取当前选择，剔除“父级也在选择里”的对象（避免拆散已有群组）
//   2. 取每个对象所在图层 + 外框（按剪切蒙板后的可见边界，辅助线一并计入）
//   3. 按容差扩张/收缩外框（expand_bounding_boxes）
//   4. Union-Find + 扫描线聚类（isOverlapped + unionSet）
//   5. 每组建一个 kGroupArt，按“图层内绘制顺序”依次移进去，保持前后关系
//   6. 校验组成员数；失败则回滚，并把原因报出来（不再静默失败）
//   7. 恢复选择、写撤销文本、汇报统计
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
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

//----------------------------------------------------------------------------
// 诊断日志
//----------------------------------------------------------------------------
namespace {

const wchar_t* kLogFileName = L"AiSmartGroup.log";

} // namespace

std::wstring SGLogPathW()
{
    wchar_t dir[MAX_PATH] = { 0 };
    const DWORD n = ::GetTempPathW(MAX_PATH, dir);
    if (n == 0 || n >= MAX_PATH) return std::wstring(kLogFileName);

    std::wstring p(dir);
    if (!p.empty() && p.back() != L'\\') p += L'\\';
    p += kLogFileName;
    return p;
}

void SGLog(const char* utf8fmt, ...)
{
    if (!utf8fmt) return;

    const std::wstring path = SGLogPathW();

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"ab") != 0 || !f) return;

    // 新建文件时写 UTF-8 BOM，记事本/VS Code 打开都不会乱码
    if (std::ftell(f) == 0) fputs("\xEF\xBB\xBF", f);

    SYSTEMTIME st;
    ::GetLocalTime(&st);
    std::fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] ",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    char buf[2048] = { 0 };
    va_list ap;
    va_start(ap, utf8fmt);
    _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, utf8fmt, ap);
    va_end(ap);

    std::fputs(buf, f);
    std::fputs("\r\n", f);
    std::fclose(f);
}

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
    ::MessageBoxW(SGMainWindow(), buf, SG_PLUGIN_TITLE_W,
                  MB_OK | MB_ICONINFORMATION);
}

namespace {

//------------------------------ 基础工具 ------------------------------------

void SGSetUndoText(const char* utf8)
{
    if (!sAIUndo) return;
    const ai::UnicodeString t = SGText(utf8);
    const ASErr err = sAIUndo->SetUndoTextUS(t, t);
    if (err != kNoErr) SGLog("SetUndoTextUS failed (err %d)", (int)err);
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

// 选择的解析结果（给统计/诊断/提示框用）
struct SGSelectionInfo {
    int         rawCount      = 0;         // 选择集原始 art 数（含群组内部）
    int         topCount      = 0;         // 剔除“父级也选中”后的顶层数
    AIArtHandle expandedRoot  = nullptr;   // 被整体展开的外层群组
    AIArtHandle groupRoot     = nullptr;   // 操作所在的群组（局部选择时也记）
    int         expandedDepth = 0;
    bool        fromGroup     = false;
    bool        insideGroup   = false;     // 是否在“群组内部”操作
    int         selectedInside = 0;        // 群组内部被显式选中的对象数
};

bool SGIsGroupArt(AIArtHandle art)
{
    if (!sAIArt || !art) return false;
    short type = 0;
    if (sAIArt->GetArtType(art, &type) != kNoErr) return false;
    return type == kGroupArt;
}

bool SGIsLayerGroup(AIArtHandle art)
{
    if (!sAIArt || !art) return false;
    ASBoolean isLayerGroup = false;
    if (sAIArt->IsArtLayerGroup(art, &isLayerGroup) != kNoErr) return false;
    return isLayerGroup != 0;
}

// 容器：群组，或对应图层/子图层的组。两者都能“展开看里面有什么”。
bool SGIsContainerArt(AIArtHandle art)
{
    return SGIsGroupArt(art) || SGIsLayerGroup(art);
}

const char* SGContainerName(AIArtHandle art)
{
    return SGIsLayerGroup(art) ? "sublayer" : "group";
}

// child 是否是 ancestor 的后代（严格下级）
bool SGIsDescendantOf(AIArtHandle child, AIArtHandle ancestor)
{
    if (!sAIArt || !child || !ancestor) return false;

    AIArtHandle p = nullptr;
    if (sAIArt->GetArtParent(child, &p) != kNoErr) return false;

    int guard = 0;
    while (p && guard++ < 4096) {
        if (p == ancestor) return true;
        AIArtHandle up = nullptr;
        if (sAIArt->GetArtParent(p, &up) != kNoErr) break;
        p = up;
    }
    return false;
}

void SGCollectChildren(AIArtHandle group, std::vector<AIArtHandle>& out);

// 取当前选择。
// items       : 参与分组的对象
// allSelected : 选择集里的全部对象（含群组内部子对象），用于最后清理选择状态
//
// 关键点：SelectedArtSet() 返回的是「所有被标记为选中的 art」。当整组 / 整层内容
// 都被选中时，Illustrator 会把“装着它们的那个容器”也一起返回（容器 + 全部后代），
// 父级去重之后顶层就只剩容器本身 —— 用户看着选了几十个，插件却只看到 1 个。
//
// 所以顶层只剩 1 个容器时必须拆开看，但要区分两种意图：
//
//   1) 容器里的子对象“全部”都被选中（或容器本身被选中）→ 整体展开，处理全部子对象
//   2) 只有其中几个被选中（白箭头局部选择）           → 只处理这几个，其它绝不碰
//
// 判定办法：数一下“选择集里属于这个容器的后代”有多少个，和容器的直接子对象数比较。
// 少 → 局部选择；相等/更多 → 整个容器被选中。
//
// 容器包括：群组（kGroupArt）和图层组/子图层（IsArtLayerGroup）。两者都能安全展开，
// 因为建组只是在容器内部重新排列子对象。
ASErr SGCollectSelection(std::vector<AIArtHandle>& items,
                         std::vector<AIArtHandle>& allSelected,
                         SGSelectionInfo* info = nullptr)
{
    items.clear();
    allSelected.clear();
    if (info) *info = SGSelectionInfo();

    if (!sAIArtSet || !sAIArt) return kNoErr;

    AIArtSet set = nullptr;
    ASErr err = sAIArtSet->NewArtSet(&set);
    if (err != kNoErr || !set) {
        SGLog("NewArtSet failed (err %d)", (int)err);
        return err;
    }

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
    } else {
        SGLog("SelectedArtSet/CountArtSet failed (err %d)", (int)err);
    }

    sAIArtSet->DisposeArtSet(&set);

    const int rawCount = (int)allSelected.size();
    const int topCount = (int)items.size();

    int depth = 0;

    // ---- 顶层只剩 1 个容器：拆开它，看用户到底选了什么 ----
    if (items.size() == 1 && SGIsContainerArt(items[0])) {
        while (items.size() == 1 && SGIsContainerArt(items[0]) && depth < 8) {
            AIArtHandle cur = items[0];

            std::vector<AIArtHandle> kids;
            SGCollectChildren(cur, kids);
            if (kids.size() < 2) {
                SGLog("expand: %s %p has %d child(ren), stop expanding",
                      SGContainerName(cur), (void*)cur, (int)kids.size());
                break;
            }

            // 选择集里属于 cur 的后代（不含 cur 自己）
            std::vector<AIArtHandle> desc;
            desc.reserve(allSelected.size());
            for (AIArtHandle a : allSelected) {
                if (a == cur) continue;
                if (SGIsDescendantOf(a, cur)) desc.push_back(a);
            }

            if (!desc.empty() && desc.size() < kids.size()) {
                // ---- 局部选择：只处理被显式选中的那几个，绝不碰容器里其它对象 ----
                const std::unordered_set<AIArtHandle> descSet(desc.begin(), desc.end());
                std::vector<AIArtHandle> picked;
                for (AIArtHandle a : desc) {
                    if (!SGHasSelectedAncestor(a, descSet))
                        picked.push_back(a);
                }
                if (!picked.empty()) {
                    items = picked;
                    if (info) {
                        info->fromGroup      = true;
                        info->insideGroup    = true;
                        info->groupRoot      = cur;
                        info->selectedInside = (int)picked.size();
                    }
                    SGLog("selection: partial inside %s %p -> %d object(s) "
                          "(selected descendants=%d, children=%d)",
                          SGContainerName(cur), (void*)cur,
                          (int)picked.size(), (int)desc.size(), (int)kids.size());
                }
                break;      // 局部选择到此为止，不再往下钻
            }

            // ---- 整个容器被选中：展开它，处理全部直接子对象 ----
            if (info) {
                if (!info->expandedRoot) info->expandedRoot = cur;
                info->groupRoot   = cur;
                info->fromGroup   = true;
                info->insideGroup = true;
            }

            items.swap(kids);
            ++depth;

            SGLog("expand: %s %p -> %d child art(s) (depth %d)",
                  SGContainerName(cur), (void*)cur, (int)items.size(), depth);
        }
    }

    // ---- 多选时把“子图层”展开 ----
    // 子图层是结构容器，不是图形对象。如果让它作为一个整体参与聚类，它的外框会盖住
    // 一大片，把周围无关的对象全并进来（“没选中的东西也被分组”就是这么来的）。
    // 真群组不动：群组是用户有意做的设计单位，整体当一块处理才是对的。
    if (items.size() > 1) {
        int subDepth = 0;
        for (; subDepth < 4; ++subDepth) {
            bool changed = false;
            std::vector<AIArtHandle> next;
            next.reserve(items.size());

            for (AIArtHandle a : items) {
                if (SGIsLayerGroup(a)) {
                    std::vector<AIArtHandle> kids;
                    SGCollectChildren(a, kids);
                    if (kids.size() >= 1) {
                        for (AIArtHandle k : kids) next.push_back(k);
                        changed = true;
                        SGLog("multi-select: expand sublayer %p -> %d child art(s)",
                              (void*)a, (int)kids.size());
                        continue;
                    }
                }
                next.push_back(a);
            }

            if (!changed) break;
            items.swap(next);
        }
    }

    if (info) {
        info->rawCount      = rawCount;
        info->topCount      = topCount;
        info->expandedDepth = depth;
    }

    SGLog("selection: raw=%d top-level=%d expanded=%d(final items=%d)",
          rawCount, topCount, depth, (int)items.size());
    return err;
}

//----------------------------------------------------------------------------
// 外框（v1.0.5 起的新规则）
//
// 老代码用 sAIArt->GetArtBounds()，它的定义等价于
//     GetArtTransformBounds(art, NULL, kVisibleBounds | kExcludeGuideBounds)
// 也就是“排掉辅助线”的可见框。两个实测问题都出在这两个 flag 上：
//
//   1) 剪切蒙版：物件被蒙板裁过之后，真正看得见的是蒙板里的那一块。
//      走 GetArtBounds 拿到的是缓存框，蒙板外被裁掉的图形照样算进去，
//      框就偏大 → 明明隔着一段距离的两个物件也会被并成一组。
//      改用 GetArtTransformBounds(kVisibleBounds, NULL) 直接按“蒙板后的可见
//      边界”算，框就是屏幕上看到的那个范围。
//
//   2) 辅助线：物件或群组里如果有辅助线（包括 View > Guides > Make Guides
//      把物件转成的辅助线），那条线也是这个物件的一部分，边界必须算上它，
//      否则框会缩到只剩图形本体，甚至缩成一个空框被当成“空对象”丢掉。
//      kVisibleBounds 默认就把辅助线算进去 —— 只有显式加 kExcludeGuideBounds
//      才会排除，而 GetArtBounds 恰好就是这么干的。
//
// 所以这里的三级取框：
//   ① kVisibleBounds                     蒙板裁剪 + 含辅助线（默认，用户要的）
//                                        且对“剪切蒙版组”再用蒙板自己的框兜一道：
//                                        可见框比蒙板框还大就取交集（见 SGClipMaskRect）
//   ② kControlBounds                     可见框为空时退到几何框（忽略蒙板/描边，
//                                        辅助线仍在里面，保证“只装着辅助线的
//                                        群组”也能拿到真实的边界）
//   ③ GetArtBounds                       最后的兼容兜底
//----------------------------------------------------------------------------

// 取框过程中各条路径用了几次（写进统计框和日志，方便确认规则真的生效）
struct SGRectStats {
    int visible       = 0;   // ① 蒙板可见边界
    int control       = 0;   // ② 几何边界兜底（可见框为空）
    int legacy        = 0;   // ③ 老接口兜底
    int guideAffected = 0;   // 含 / 不含辅助线的结果不同 → 确实吃到了辅助线
    int maskClipped   = 0;   // 可见框比蒙板还大，被蒙板框裁掉过 → 蒙板规则真的生效
};

// 用指定 flags 取一次框；失败返回 false
bool SGTryArtBounds(AIArtHandle art, ai::int32 flags, sg::Rect& out)
{
    if (!sAIArt || !art || !sAIArt->GetArtTransformBounds) return false;

    AIRealRect b;
    b.left = b.top = b.right = b.bottom = 0.0;

    const ASErr err = sAIArt->GetArtTransformBounds(art, nullptr, flags, &b);
    if (err != kNoErr) {
        SGLog("GetArtTransformBounds(art=%p, flags=0x%X) failed (err %d)",
              (void*)art, (unsigned)flags, (int)err);
        return false;
    }

    out.left   = b.left;
    out.right  = b.right;
    out.bottom = b.bottom;
    out.top    = b.top;
    sg::Normalize(out);
    return true;
}

// 空框：宽高都不大于 0（注意横向/纵向的一条线只有一个方向是 0，不算空）
inline bool SGIsEmptyRect(const sg::Rect& r)
{
    return sg::Width(r) <= 0.0 && sg::Height(r) <= 0.0;
}

inline bool SGRectNearlySame(const sg::Rect& a, const sg::Rect& b, double eps = 0.01)
{
    return std::fabs(a.left - b.left)     <= eps &&
           std::fabs(a.right - b.right)   <= eps &&
           std::fabs(a.bottom - b.bottom) <= eps &&
           std::fabs(a.top - b.top)       <= eps;
}

// outer 是否完整包住 inner
inline bool SGRectContains(const sg::Rect& outer, const sg::Rect& inner, double eps = 0.01)
{
    return inner.left   >= outer.left   - eps &&
           inner.right  <= outer.right  + eps &&
           inner.bottom >= outer.bottom - eps &&
           inner.top    <= outer.top    + eps;
}

inline sg::Rect SGRectIntersect(const sg::Rect& a, const sg::Rect& b)
{
    sg::Rect r;
    r.left   = (a.left   > b.left)   ? a.left   : b.left;
    r.right  = (a.right  < b.right)  ? a.right  : b.right;
    r.bottom = (a.bottom > b.bottom) ? a.bottom : b.bottom;
    r.top    = (a.top    < b.top)    ? a.top    : b.top;
    return r;
}

//----------------------------------------------------------------------------
// 剪切蒙版组：直接拿"蒙板自己的框"当物件的边界
//
// kVisibleBounds 按设计就该裁掉蒙板外面的部分，但实测有些文件（缓存框没刷新、
// 或者蒙板本身是复合路径/文字）会返回没裁过的框，框会明显偏大 —— 明明隔着很远的
// 两个物件因此被并到一起。这里按 SDK 的语义自己找一遍蒙板对象（直接子对象里带
// kArtIsClipMask 的那个/那几个），用它的几何框兜住：只在可见框"大到超出蒙板"
// 的时候取交集，所以可见框本来就正确时一个点都不会改。
//
// 多个蒙板时取交集；蒙板数量、命中次数都会写日志。
//----------------------------------------------------------------------------
bool SGClipMaskRect(AIArtHandle art, sg::Rect& out, int* maskCount = nullptr)
{
    if (!sAIArt || !art || !SGIsGroupArt(art)) return false;

    ai::int32 groupAttr = 0;
    if (sAIArt->GetArtUserAttr(art, kArtIsClipMask, &groupAttr) != kNoErr) return false;
    if ((groupAttr & kArtIsClipMask) == 0) return false;      // 不是剪切蒙版组

    std::vector<AIArtHandle> kids;
    SGCollectChildren(art, kids);
    if (kids.empty()) return false;

    bool     any = false;
    sg::Rect acc;
    int      n = 0;

    for (AIArtHandle k : kids) {
        ai::int32 attr = 0;
        if (sAIArt->GetArtUserAttr(k, kArtIsClipMask, &attr) != kNoErr) continue;
        if ((attr & kArtIsClipMask) == 0) continue;

        // 蒙板是"剪切范围"本身，用几何框（kControlBounds）：不带描边、不跟着蒙板自己再裁
        sg::Rect r;
        if (!SGTryArtBounds(k, kControlBounds, r) || SGIsEmptyRect(r)) continue;

        if (!any) { acc = r; any = true; }
        else      { acc = SGRectIntersect(acc, r); }
        ++n;
    }

    if (!any || SGIsEmptyRect(acc)) return false;
    sg::Normalize(acc);
    out = acc;
    if (maskCount) *maskCount = n;
    return true;
}

// 取外框（AI 坐标：Y 向上，单位 pt）。stats 可为 nullptr。
bool SGGetArtRect(AIArtHandle art, sg::Rect& r, SGRectStats* stats = nullptr)
{
    if (!sAIArt || !art) return false;

    // ---- ① 蒙板后的可见边界（kVisibleBounds 默认已含辅助线）----
    sg::Rect vis;
    const bool hasVis = SGTryArtBounds(art, kVisibleBounds, vis);

    // “排掉辅助线”的那一份：关掉选项时用它；开着选项时只用来做统计（确认辅助线生效）
    const bool wantNoGuide = !gOptions.includeGuides || (stats != nullptr);
    sg::Rect noGuide;
    const bool hasNoGuide = wantNoGuide &&
        SGTryArtBounds(art, kVisibleBounds | kExcludeGuideBounds, noGuide);

    if (!gOptions.includeGuides && hasNoGuide && !SGIsEmptyRect(noGuide)) {
        r = noGuide;                       // 用户在选项里主动要求不计辅助线
        if (stats) ++stats->visible;
        return true;
    }

    if (hasVis && !SGIsEmptyRect(vis)) {
        // 先留一份“蒙板兜底前”的框：下面比较辅助线时要用原始值，
        // 否则会被蒙板收窄的影响混进来，统计就不准了。
        const sg::Rect visFull = vis;

        // 剪切蒙版组：可见框比蒙板框还大 → 说明没裁干净，用蒙板框把它兜住。
        // 可见框本来就正确时 SGRectContains 成立，这里什么都不改。
        {
            int      masks = 0;
            sg::Rect mask;
            if (SGClipMaskRect(art, mask, &masks) && !SGRectContains(mask, vis)) {
                const sg::Rect clipped = SGRectIntersect(vis, mask);
                if (!SGIsEmptyRect(clipped)) {
                    SGLog("bounds: art %p clip group: visible [%.3f,%.3f,%.3f,%.3f] "
                          "-> mask [%.3f,%.3f,%.3f,%.3f] (masks=%d)",
                          (void*)art, vis.left, vis.bottom, vis.right, vis.top,
                          clipped.left, clipped.bottom, clipped.right, clipped.top, masks);
                    vis = clipped;
                    if (stats) ++stats->maskClipped;
                }
            }
        }

        r = vis;
        if (stats) ++stats->visible;

        // 两份结果不一样 → 这个物件确实带了辅助线，边界因为辅助线被撑大了。
        // 只做统计/日志，不影响取到的框。
        if (gOptions.includeGuides && stats &&
            hasNoGuide && !SGIsEmptyRect(noGuide) && !SGRectNearlySame(visFull, noGuide)) {
            ++stats->guideAffected;
            SGLog("bounds: art %p has guide(s) in bounds "
                  "[%.3f,%.3f,%.3f,%.3f] vs no-guide [%.3f,%.3f,%.3f,%.3f]",
                  (void*)art, visFull.left, visFull.bottom, visFull.right, visFull.top,
                  noGuide.left, noGuide.bottom, noGuide.right, noGuide.top);
        }
        return true;
    }

    // 可见框为空但“排掉辅助线”的框有内容：说明这个对象只剩下辅助线之外的东西
    if (hasNoGuide && !SGIsEmptyRect(noGuide)) {
        r = noGuide;
        if (stats) ++stats->visible;
        return true;
    }

    // ---- ② 可见框为空：退到几何边界（忽略蒙板与描边，辅助线仍在）----
    sg::Rect ctl;
    if (SGTryArtBounds(art, kControlBounds, ctl) && !SGIsEmptyRect(ctl)) {
        r = ctl;
        if (stats) ++stats->control;
        SGLog("bounds: art %p visible bounds empty -> geometry [%.3f,%.3f,%.3f,%.3f]",
              (void*)art, ctl.left, ctl.bottom, ctl.right, ctl.top);
        return true;
    }

    // ---- ③ 老接口兜底 ----
    if (hasVis) {                       // 有框但宽高都是 0：单点对象，照原样返回
        r = vis;
        if (stats) ++stats->visible;
        return true;
    }

    AIRealRect b;
    b.left = b.top = b.right = b.bottom = 0.0;
    const ASErr err = sAIArt->GetArtBounds(art, &b);
    if (err != kNoErr) {
        SGLog("GetArtBounds(art=%p) failed (err %d)", (void*)art, (int)err);
        return false;
    }

    r.left   = b.left;
    r.right  = b.right;
    r.bottom = b.bottom;
    r.top    = b.top;
    sg::Normalize(r);
    if (stats) ++stats->legacy;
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

// 组里现在有几个子对象
int SGCountChildren(AIArtHandle group)
{
    if (!sAIArt || !group) return 0;

    AIArtHandle child = nullptr;
    if (sAIArt->GetArtFirstChild(group, &child) != kNoErr || !child) return 0;

    int n = 0;
    int guard = 0;
    while (child && guard++ < 1000000) {
        ++n;
        AIArtHandle next = nullptr;
        if (sAIArt->GetArtSibling(child, &next) != kNoErr) break;
        child = next;
    }
    return n;
}

void SGCollectChildren(AIArtHandle group, std::vector<AIArtHandle>& out)
{
    out.clear();
    if (!sAIArt || !group) return;

    AIArtHandle child = nullptr;
    if (sAIArt->GetArtFirstChild(group, &child) != kNoErr || !child) return;

    int guard = 0;
    while (child && guard++ < 1000000) {
        out.push_back(child);
        AIArtHandle next = nullptr;
        if (sAIArt->GetArtSibling(child, &next) != kNoErr) break;
        child = next;
    }
}

// 一个图层内的绘制顺序（由下到上）：art -> 序号
bool SGPaintOrderMap(AILayerHandle layer, std::unordered_map<AIArtHandle, int>& out)
{
    out.clear();
    if (!sAIArtSet || !layer) return false;

    AIArtSet set = nullptr;
    if (sAIArtSet->NewArtSet(&set) != kNoErr || !set) return false;

    bool ok = false;
    if (sAIArtSet->LayerArtSet(layer, set) == kNoErr) {
        size_t n = 0;
        if (sAIArtSet->CountArtSet(set, &n) == kNoErr) {
            out.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                AIArtHandle a = nullptr;
                if (sAIArtSet->IndexArtSet(set, i, &a) == kNoErr && a)
                    out[a] = static_cast<int>(i);
            }
            ok = !out.empty();
        }
    }

    sAIArtSet->DisposeArtSet(&set);
    return ok;
}

// 群组内部的绘制顺序（由下到上）：child -> 序号
// 展开外层群组之后，成员都在群组里面，LayerArtSet() 只看得到群组本身，
// 拿不到子对象顺序，所以这里直接按兄弟链枚举。
bool SGSiblingOrderMap(AIArtHandle parent, std::unordered_map<AIArtHandle, int>& out)
{
    out.clear();
    if (!sAIArt || !parent) return false;

    AIArtHandle child = nullptr;
    if (sAIArt->GetArtFirstChild(parent, &child) != kNoErr || !child) return false;

    int i = 0, guard = 0;
    while (child && guard++ < 1000000) {
        out[child] = i++;
        AIArtHandle next = nullptr;
        if (sAIArt->GetArtSibling(child, &next) != kNoErr) break;
        child = next;
    }
    return !out.empty();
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

//------------------------------ 分组 ---------------------------------------

struct SGItem {
    AIArtHandle   art   = nullptr;
    AILayerHandle layer = nullptr;
    AIArtHandle   parent = nullptr;      // 所在群组；顶层对象为 nullptr（父级是图层）
    sg::Rect      rect;
    long long     orderKey = 0;          // 遍历序号：0 = 最前面（最上层）
};

// 把 members 合成一个群组。
// members 必须已按遍历顺序排好：**前面 = 上层**（AI 的 GetArtSibling 遍历就是这样，
// 见 AIArt.h 的 AIArtOrder：“Before means above or in front in the paint order”）。
// 失败返回 nullptr，并已把成员放回原位。
AIArtHandle SGBuildGroup(std::vector<SGItem>& items, const std::vector<int>& members)
{
    if (members.size() < 2) return nullptr;

    // 在最上层那个成员的位置建组（和 AI 自己的“编组”行为一致）
    AIArtHandle group = nullptr;
    const ASErr newErr = sAIArt->NewArt(kGroupArt, kPlaceAbove,
                                        items[members.front()].art, &group);
    if (newErr != kNoErr || !group) {
        SGLog("NewArt(kGroupArt) failed (err %d / 0x%X)", (int)newErr, (unsigned)newErr);
        return nullptr;
    }

    // 关键：必须从“最后面”往“最前面”依次塞进 kPlaceInsideOnTop。
    // kPlaceInsideOnTop 每次都把对象放到最上层，所以倒着插进去，最终顺序才和原来一致。
    // v1.0.2 是正着插的，结果整组前后关系被翻转 —— 这就是“顺序错乱”的根因。
    int moved = 0;
    for (auto it = members.rbegin(); it != members.rend(); ++it) {
        AIArtHandle art = items[*it].art;
        const ASErr e = sAIArt->ReorderArt(art, kPlaceInsideOnTop, group);

        AIArtHandle parent = nullptr;
        const bool inside = (e == kNoErr) &&
                            sAIArt->GetArtParent(art, &parent) == kNoErr &&
                            parent == group;
        if (inside) {
            ++moved;
        } else {
            SGLog("ReorderArt(art=%p, into group=%p) failed: err=%d parent=%p",
                  (void*)art, (void*)group, (int)e, (void*)parent);
        }
    }

    const int children = SGCountChildren(group);
    SGLog("group built: members=%d moved=%d children=%d",
          (int)members.size(), moved, children);

    if (children < 2) {
        // 建组成功但装不进东西（跨图层 / 锁定 / 隔离模式等）：
        // 这种“空组”用户完全看不见，v1.0 就是在这里静默失败的。
        // 回滚：把已经挪进去的成员按原顺序放回来，再删掉空组。
        std::vector<AIArtHandle> kids;              // 前 -> 后
        SGCollectChildren(group, kids);
        for (AIArtHandle k : kids) {                // 前 -> 后依次放到组前面
            sAIArt->ReorderArt(k, kPlaceAbove, group);
        }
        sAIArt->DisposeArt(group);
        SGLog("rollback: disposed empty group (children=%d)", children);
        return nullptr;
    }

    return group;
}

} // namespace

//----------------------------------------------------------------------------
// 智能群组
//----------------------------------------------------------------------------
ASErr SGCmdSmartGroup(bool showDialog)
{
    SGLog("---- 智能群组 start (dialog=%d) ----", showDialog ? 1 : 0);

    if (!SGCoreSuitesReady()) {
        SGLog("ABORT: core suites missing (art=%p artSet=%p menu=%p)",
              (void*)sAIArt, (void*)sAIArtSet, (void*)sAIMenu);
        SGSayf(L"插件没有正确初始化（套件指针为空）。\n\n"
               L"请先重启 Illustrator；如果还是不行，把日志发我：\n%s",
               SGLogPathW().c_str());
        return kNoErr;
    }

    SGEnsureOptionalSuites();

    if (showDialog) {
        if (!SGShowOptionsDialog(gOptions)) {
            SGLog("user cancelled the options dialog");
            return kNoErr;   // 用户取消
        }
        SGOptionsSave();
        SGLog("options: tol=%.3f unit=%d sameLayer=%d select=%d report=%d",
              gOptions.tolerance, gOptions.unit, (int)gOptions.sameLayer,
              (int)gOptions.selectResult, (int)gOptions.showReport);
    }

    std::vector<AIArtHandle> selected, allSelected;
    SGSelectionInfo sel;
    ASErr err = SGCollectSelection(selected, allSelected, &sel);
    if (err != kNoErr) {
        SGSayf(L"读取选择失败（错误码 %d）。\n\n日志：%s", (int)err, SGLogPathW().c_str());
        return err;
    }

    if (selected.size() < 2) {
        if (sel.expandedRoot) {
            SGSayf(L"你选中的是 1 个群组/子图层，但里面只有 %d 个可处理的对象，无法再分组。\n\n"
                   L"提示：如果里面其实有多个对象，可能被锁定/隐藏了；\n"
                   L"把容器解开（Ctrl+Shift+G）后重新选择也可以。\n\n日志：%s",
                   (int)selected.size(), SGLogPathW().c_str());
        } else if (sel.insideGroup) {
            SGSayf(L"你在群组内部只选中了 %d 个对象，至少需要 2 个。\n\n"
                   L"提示：用直接选择工具（白色箭头）再框选/加选一个，\n"
                   L"或者直接选中整个群组（插件会问你确认）。\n\n日志：%s",
                   (int)selected.size(), SGLogPathW().c_str());
        } else {
            SGSayf(L"智能群组至少需要 2 个对象，当前选中 %d 个。\n\n"
                   L"提示：如果对象在群组里，直接选中那个群组就行，插件会自动展开；\n"
                   L"或在画布上框选、按住 Shift 逐个加选。\n\n日志：%s",
                   (int)selected.size(), SGLogPathW().c_str());
        }
        SGLog("ABORT: not enough objects (expanded=%d)", sel.expandedDepth);
        return kNoErr;
    }

    if (sel.fromGroup) {
        SGLog("operating inside group %p (depth %d, %d objects, whole-group=%d)",
              (void*)sel.groupRoot, sel.expandedDepth, (int)selected.size(),
              sel.expandedRoot ? 1 : 0);
    }

    // ---- 1. 外框 + 图层 + 父级 ----
    // 外框规则见上面 SGGetArtRect 的注释：按剪切蒙板后的可见边界，辅助线计入。
    std::vector<SGItem> items;
    items.reserve(selected.size());
    SGRectStats bstats;

    for (AIArtHandle a : selected) {
        sg::Rect r;
        if (!SGGetArtRect(a, r, &bstats)) continue;
        if (sg::Width(r) <= 0.0 && sg::Height(r) <= 0.0) {
            SGLog("skip zero-size art %p", (void*)a);
            continue;                       // 空群组 / 单点对象
        }

        AILayerHandle layer = nullptr;
        if (sAIArt->GetLayerOfArt(a, &layer) != kNoErr) {
            SGLog("GetLayerOfArt(art=%p) failed, treat as unknown layer", (void*)a);
            layer = nullptr;
        }

        AIArtHandle parent = nullptr;
        if (sAIArt->GetArtParent(a, &parent) != kNoErr) parent = nullptr;

        SGItem it;
        it.art    = a;
        it.layer  = layer;
        it.parent = parent;
        it.rect   = r;
        items.push_back(it);
    }

    if (items.size() < 2) {
        SGSayf(L"有效对象不足 2 个（可能选到了空群组或单点对象）。\n\n日志：%s",
               SGLogPathW().c_str());
        SGLog("ABORT: only %d usable items", (int)items.size());
        return kNoErr;
    }

    // 整体展开一个大群组时先确认：这种操作一次会动几百个对象，
    // 而用户可能以为自己只选了看得见的那几个（v1.0.2 就是这么出事的）。
    if (sel.expandedRoot && items.size() > 200) {
        wchar_t q[600] = { 0 };
        _snwprintf_s(q, _countof(q), _TRUNCATE,
            L"你选中的是 1 个群组/子图层，插件会把它里面的 %d 个对象全部重新分组。\n\n"
            L"如果只想处理其中一部分，请点“否”，然后用直接选择工具（白色箭头）\n"
            L"只框选那几个对象，再执行一次。\n\n继续吗？",
            (int)items.size());

        if (::MessageBoxW(SGMainWindow(), q, L"兰雅智能群组  确认",
                          MB_YESNO | MB_ICONWARNING) != IDYES) {
            SGLog("ABORT: user cancelled big-group expansion (%d objects)", (int)items.size());
            return kNoErr;
        }
    }

    // ---- 2. 按图层分桶 + 计算绘制顺序（前 -> 后，序号 0 = 最上层）----
    // 顶层对象：用 LayerArtSet() 的文档顺序；
    // 群组内部对象：LayerArtSet() 只看得到群组本身，得按兄弟链枚举。
    std::map<AILayerHandle, std::vector<int>> byLayer;
    for (size_t i = 0; i < items.size(); ++i)
        byLayer[items[i].layer].push_back(static_cast<int>(i));

    std::map<AILayerHandle, std::unordered_map<AIArtHandle, int>> layerOrder;
    for (auto& kv : byLayer) {
        bool allTopLevel = true;
        for (int idx : kv.second) {
            if (items[idx].parent) { allTopLevel = false; break; }
        }
        std::unordered_map<AIArtHandle, int> order;
        if (allTopLevel && SGPaintOrderMap(kv.first, order))
            layerOrder[kv.first] = std::move(order);
        else if (!allTopLevel)
            SGLog("layer %p: contains art inside group(s), use sibling order", (void*)kv.first);

        SGLog("layer %p: %d item(s)", (void*)kv.first, (int)kv.second.size());
    }

    std::map<AIArtHandle, std::unordered_map<AIArtHandle, int>> siblingOrder;
    std::map<AIArtHandle, int> parentRank;
    for (size_t i = 0; i < items.size(); ++i) {
        const AIArtHandle p = items[i].parent;
        if (!p || siblingOrder.find(p) != siblingOrder.end()) continue;

        std::unordered_map<AIArtHandle, int> order;
        if (SGSiblingOrderMap(p, order)) {
            siblingOrder[p] = std::move(order);
            parentRank[p]   = static_cast<int>(parentRank.size()) + 1;
            SGLog("group %p: sibling order of %d child(ren)", (void*)p, (int)siblingOrder[p].size());
        }
    }

    for (size_t i = 0; i < items.size(); ++i) {
        SGItem& it = items[i];
        long long key = static_cast<long long>(i);       // 兜底：保持选择集顺序

        if (!it.parent) {
            const auto lo = layerOrder.find(it.layer);
            if (lo != layerOrder.end()) {
                const auto f = lo->second.find(it.art);
                if (f != lo->second.end()) key = f->second;
            }
        } else {
            const auto so = siblingOrder.find(it.parent);
            if (so != siblingOrder.end()) {
                const auto f = so->second.find(it.art);
                if (f != so->second.end())
                    key = static_cast<long long>(parentRank[it.parent]) * 1000000LL + f->second;
            }
        }
        it.orderKey = key;
    }

    for (auto& kv : byLayer) {
        std::stable_sort(kv.second.begin(), kv.second.end(),
                         [&](int a, int b) { return items[a].orderKey < items[b].orderKey; });
    }

    // 把 members 按原绘制顺序（前 -> 后）排好，建组时再倒着插进群组
    auto sortByPaintOrder = [&](std::vector<int>& members) {
        std::stable_sort(members.begin(), members.end(),
                         [&](int a, int b) { return items[a].orderKey < items[b].orderKey; });
    };

    const double tolerance = gOptions.ToleranceInPoints();
    const auto   tStart    = std::chrono::high_resolution_clock::now();

    // ---- 3. 聚类 ----
    // sameLayer=true ：逐图层独立聚类（AI 的群组本来就不能跨图层，这样最稳）
    // sameLayer=false：全局聚类，之后建组时再按图层拆开（同组跨图层会拆成多组）
    sg::ClusterStats stats;
    std::vector<std::vector<int>> clusters;

    if (gOptions.sameLayer) {
        for (auto& kv : byLayer) {
            std::vector<sg::Rect> rects;
            rects.reserve(kv.second.size());
            for (int idx : kv.second) rects.push_back(items[idx].rect);

            const std::vector<std::vector<int>> part =
                sg::ClusterRects(rects, tolerance, &stats);

            for (const auto& g : part) {
                std::vector<int> mapped;
                mapped.reserve(g.size());
                for (int k : g) mapped.push_back(kv.second[static_cast<size_t>(k)]);
                clusters.push_back(std::move(mapped));
            }
        }
    } else {
        std::vector<sg::Rect> rects;
        rects.reserve(items.size());
        for (const SGItem& it : items) rects.push_back(it.rect);
        clusters = sg::ClusterRects(rects, tolerance, &stats);
    }

    const auto tClustered = std::chrono::high_resolution_clock::now();

    // ---- 4. 建组 ----
    SGSetUndoText("兰雅智能群组");

    std::vector<AIArtHandle> results;
    results.reserve(clusters.size());

    int groupCount = 0;
    int soloCount  = 0;
    int splitCount = 0;   // 一个簇里跨了图层/跨了容器，被拆成多组
    int failCount  = 0;   // 建组失败（已回滚）

    for (const auto& cluster : clusters) {
        // 一个簇里可能混着不同图层、甚至不同父容器的对象 —— 先按 (图层, 父容器) 再分一次。
        // 跨容器 ReorderArt 会失败，与其建空组回滚，不如一开始就分开建。
        std::map<std::pair<AILayerHandle, AIArtHandle>, std::vector<int>> parts;
        for (int idx : cluster) parts[{items[idx].layer, items[idx].parent}].push_back(idx);
        if (parts.size() > 1) ++splitCount;

        for (auto& kv : parts) {
            std::vector<int> members = kv.second;          // 拷贝，后面要排序
            sortByPaintOrder(members);                     // 前 -> 后

            if (members.size() < 2) {                      // 单独一个对象，不建组
                ++soloCount;
                results.push_back(items[members.front()].art);
                continue;
            }

            AIArtHandle group = SGBuildGroup(items, members);
            if (group) {
                results.push_back(group);
                ++groupCount;
            } else {
                ++failCount;
                for (int idx : members) results.push_back(items[idx].art);
            }
        }
    }

    // ---- 4.5 在群组内部操作的情况，只记录，不动结构 ----
    // v1.0.2 曾试图把新组“抬到外层同级”再删掉外层空壳，实测 ReorderArt 在
    // 图层层级上会静默失败，反而可能打乱顺序 —— 已去掉。新组就留在原群组内部，
    // 需要拍平的话用户自己 Ctrl+Shift+G 一次即可（结果是一步可撤销的）。
    if (sel.insideGroup) {
        SGLog("inside group: new groups are nested in %p (no hoisting)", (void*)sel.groupRoot);
    }

    // ---- 5. 收尾 ----
    SGSetResultSelection(allSelected, results, gOptions.selectResult);
    if (sAIDocument) sAIDocument->RedrawDocument();

    const auto tEnd = std::chrono::high_resolution_clock::now();
    const double msCluster = std::chrono::duration<double, std::milli>(tClustered - tStart).count();
    const double msTotal   = std::chrono::duration<double, std::milli>(tEnd - tStart).count();

    SGLog("done: items=%d groups=%d solo=%d split=%d failed=%d tolPt=%.3f ms=%.1f "
          "bounds[visible=%d control=%d legacy=%d guideAffected=%d maskClipped=%d includeGuides=%d]",
          (int)items.size(), groupCount, soloCount, splitCount, failCount,
          tolerance, msTotal, bstats.visible, bstats.control, bstats.legacy,
          bstats.guideAffected, bstats.maskClipped, gOptions.includeGuides ? 1 : 0);

    const wchar_t* unitName = (gOptions.unit == 0) ? L"mm" : L"pt";

    // 外框是怎么算的（蒙板 / 辅助线这两条规则用户要能确认真的生效）
    wchar_t boundsNote[768] = { 0 };
    {
        wchar_t tail[320] = { 0 };
        if (bstats.maskClipped > 0)
            _snwprintf_s(tail, _countof(tail), _TRUNCATE,
                         L"；%d 个剪切蒙版对象的外框按蒙板收窄过", bstats.maskClipped);
        if (bstats.control > 0) {
            wchar_t more[160] = { 0 };
            _snwprintf_s(more, _countof(more), _TRUNCATE,
                         L"；另有 %d 个对象可见边界为空（多半只装着辅助线），已按几何边界兜底",
                         bstats.control);
            wcsncat_s(tail, _countof(tail), more, _TRUNCATE);
        }
        _snwprintf_s(boundsNote, _countof(boundsNote), _TRUNCATE,
                     L"\n外框：按剪切蒙板后的可见边界计算（辅助线%s），"
                     L"其中 %d 个对象的外框因辅助线而变大%s",
                     gOptions.includeGuides ? L"计入" : L"不计入",
                     bstats.guideAffected, tail);
    }

    // 选择是怎么解析出来的（选到群组时自动展开过，得让用户知道）
    wchar_t selNote[512] = { 0 };
    if (sel.fromGroup) {
        if (sel.expandedRoot) {
            _snwprintf_s(selNote, _countof(selNote), _TRUNCATE,
                         L"\n选择：你选中了 1 个群组/子图层，已展开为 %d 个对象（新组留在这个容器内部）。",
                         (int)items.size());
        } else {
            _snwprintf_s(selNote, _countof(selNote), _TRUNCATE,
                         L"\n选择：在群组内部操作，只处理你选中的 %d 个对象。",
                         (int)items.size());
        }
    }

    // 出问题的时候一定要说话 —— 不能因为用户关了“显示统计”就一片沉默
    const bool mustReport = gOptions.showReport || groupCount == 0 ||
                            failCount > 0 || splitCount > 0;

    if (mustReport) {
        if (groupCount == 0 && failCount == 0) {
            SGSayf(L"共处理 %d 个对象，没有找到互相重叠的对象。%s%s\n\n"
                   L"当前容差 %.2f %s。\n"
                   L"如果希望把“靠得比较近”的对象也并成一组，请把容差调大（例如 1~3 mm）。",
                   (int)items.size(), selNote, boundsNote,
                   gOptions.tolerance, unitName);
        } else if (groupCount == 0 && failCount > 0) {
            SGSayf(L"处理对象：%d 个\n"
                   L"生成群组：0 组（%d 组创建失败，已回滚）%s%s\n\n"
                   L"常见原因：对象在锁定的图层、选到了隔离模式外的对象，\n"
                   L"或对象被“复合路径/符号”限制。\n\n日志：%s",
                   (int)items.size(), failCount, selNote, boundsNote,
                   SGLogPathW().c_str());
        } else {
            wchar_t extra[1024] = { 0 };
            if (failCount > 0) {
                _snwprintf_s(extra, _countof(extra), _TRUNCATE,
                             L"\n注意：%d 组创建失败，已回滚（详见日志）。", failCount);
            } else if (splitCount > 0) {
                _snwprintf_s(extra, _countof(extra), _TRUNCATE,
                             L"\n注意：有 %d 处跨图层/跨群组的对象被拆成了多组"
                             L"（Illustrator 的群组不能跨图层或跨容器）。", splitCount);
            }

            SGSayf(L"处理对象：%d 个\n"
                   L"生成群组：%d 组（另有 %d 个对象单独保留）\n"
                   L"容差：%.2f %s（= %.2f pt）\n"
                   L"碰撞检测：%lld 对象对，合并 %lld 次\n"
                   L"耗时：聚类 %.1f ms，总计 %.1f ms%s%s%s",
                   (int)items.size(), groupCount, soloCount,
                   gOptions.tolerance, unitName, tolerance,
                   stats.pairTests, stats.unions,
                   msCluster, msTotal, selNote, boundsNote, extra);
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
    SGLog("---- 预览容差框 start ----");

    SGEnsureOptionalSuites();

    if (!sAIArt || !sAIPath) {
        SGLog("ABORT: art/path suite missing (art=%p path=%p)", (void*)sAIArt, (void*)sAIPath);
        SGSayf(L"插件没有正确初始化（Art/Path 套件为空）。\n\n日志：%s", SGLogPathW().c_str());
        return kNoErr;
    }

    std::vector<AIArtHandle> selected, allSelected;
    const ASErr err = SGCollectSelection(selected, allSelected);
    if (err != kNoErr) return err;
    if (selected.empty()) {
        SGSayf(L"请先选中要预览的对象。");
        return kNoErr;
    }

    const double tolerance = gOptions.ToleranceInPoints();

    SGSetUndoText("预览容差框");

    AIArtHandle boxGroup = nullptr;
    if (sAIArt->NewArt(kGroupArt, kPlaceAboveAll, nullptr, &boxGroup) != kNoErr || !boxGroup) {
        SGSayf(L"无法创建辅助图形。\n\n日志：%s", SGLogPathW().c_str());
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
        if (!path) {
            SGLog("SGCreateRectArt failed for art %p", (void*)art);
            continue;
        }
        if (hasStyle) sAIPathStyle->SetPathStyle(path, &style);
        ++made;
    }

    if (made == 0) {
        sAIArt->DisposeArt(boxGroup);
        SGSayf(L"没有可预览的对象。\n\n日志：%s", SGLogPathW().c_str());
        return kNoErr;
    }

    // 选中辅助图形，方便用户直接删掉
    for (AIArtHandle a : allSelected) sAIArt->SetArtUserAttr(a, kArtSelected, 0);
    sAIArt->SetArtUserAttr(boxGroup, kArtSelected, kArtSelected);
    if (sAIDocument) { sAIDocument->SyncDocument(); sAIDocument->RedrawDocument(); }

    SGLog("preview: %d box(es), tolPt=%.3f", made, tolerance);

    SGSayf(L"已生成 %d 个容差框（容差 %.2f %s）。\n"
           L"外框取剪切蒙板后的可见边界，辅助线%s。\n"
           L"这些是普通图形，看完直接按 Delete 删除即可。",
           made, gOptions.tolerance, (gOptions.unit == 0) ? L"mm" : L"pt",
           gOptions.includeGuides ? L"已计入" : L"不计入");
    return kNoErr;
}

//----------------------------------------------------------------------------
// 诊断：一次性把“为什么没反应”需要的信息全列出来
//----------------------------------------------------------------------------
ASErr SGCmdDiagnostics()
{
    AIDocumentHandle doc = nullptr;
    const bool hasDoc = (sAIDocument && sAIDocument->GetDocument(&doc) == kNoErr && doc);

    SGEnsureOptionalSuites();

    std::vector<AIArtHandle> selected, allSelected;
    SGSelectionInfo sel;
    if (SGCoreSuitesReady())
        SGCollectSelection(selected, allSelected, &sel);

    std::set<AILayerHandle> layers;
    for (AIArtHandle a : selected) {
        AILayerHandle layer = nullptr;
        if (sAIArt && sAIArt->GetLayerOfArt(a, &layer) == kNoErr)
            layers.insert(layer);
    }

    wchar_t expandNote[256] = { 0 };
    if (sel.fromGroup) {
        _snwprintf_s(expandNote, _countof(expandNote), _TRUNCATE,
                     L"（选中群组，已自动展开 %d 层）", sel.expandedDepth > 0 ? sel.expandedDepth : 0);
    }

    wchar_t buf[2048] = { 0 };
    _snwprintf_s(buf, _countof(buf), _TRUNCATE,
        L"兰雅智能群组 " SG_PLUGIN_VERSION_W L"  诊断\n"
        L"（" SG_PLUGIN_AUTHOR_W L"）\n"
        L"————————————————————\n"
        L"文档：%s\n"
        L"当前选择：%d 个对象（顶层 %d 个，分布在 %d 个图层）%s\n"
        L"参数：容差 %.2f %s（= %.3f pt），同图层=%s，选中结果=%s\n"
        L"     辅助线计入外框=%s\n"
        L"外框：剪切蒙板后的可见边界；辅助线%s\n\n"
        L"套件：Art %s / ArtSet %s / Menu %s / Undo %s\n"
        L"      Doc %s / Path %s / PathStyle %s / Layer %s\n\n"
        L"日志文件（每次执行都会追加）：\n%s",
        hasDoc ? L"已打开" : L"没有打开的文档",
        (int)allSelected.size(), (int)selected.size(), (int)layers.size(), expandNote,
        gOptions.tolerance, (gOptions.unit == 0) ? L"mm" : L"pt",
        gOptions.ToleranceInPoints(),
        gOptions.sameLayer ? L"是" : L"否",
        gOptions.selectResult ? L"是" : L"否",
        gOptions.includeGuides ? L"是" : L"否",
        gOptions.includeGuides ? L"计入" : L"不计入",
        sAIArt ? L"OK" : L"NULL", sAIArtSet ? L"OK" : L"NULL",
        sAIMenu ? L"OK" : L"NULL", sAIUndo ? L"OK" : L"NULL",
        sAIDocument ? L"OK" : L"NULL", sAIPath ? L"OK" : L"NULL",
        sAIPathStyle ? L"OK" : L"NULL", sAILayer ? L"OK" : L"NULL",
        SGLogPathW().c_str());

    SGLog("diagnostics: doc=%d selected=%d top=%d layers=%d tolPt=%.3f includeGuides=%d "
          "suites[art=%d set=%d menu=%d undo=%d doc=%d path=%d style=%d layer=%d]",
          hasDoc ? 1 : 0, (int)allSelected.size(), (int)selected.size(),
          (int)layers.size(), gOptions.ToleranceInPoints(), gOptions.includeGuides ? 1 : 0,
          sAIArt != nullptr, sAIArtSet != nullptr, sAIMenu != nullptr,
          sAIUndo != nullptr, sAIDocument != nullptr, sAIPath != nullptr,
          sAIPathStyle != nullptr, sAILayer != nullptr);

    ::MessageBoxW(SGMainWindow(), buf, L"兰雅智能群组  诊断", MB_OK | MB_ICONINFORMATION);
    return kNoErr;
}

//----------------------------------------------------------------------------
// 关于
//----------------------------------------------------------------------------
ASErr SGCmdAbout()
{
    ::MessageBoxW(SGMainWindow(),
        L"兰雅智能群组  " SG_PLUGIN_VERSION_W L"\n"
        L"—— 按蒙板边界与辅助线自动群组 ——\n\n"
        L"作者：" SG_PLUGIN_AUTHOR_W L"\n"
        L"站点：lyvba.com\n\n"
        L"按外框重叠关系自动群组对象。外框取“剪切蒙板后的可见边界”，\n"
        L"物件/群组里的辅助线（含物件转成的辅助线）同样计入边界。\n"
        L"算法为 Union-Find（并查集）合并相交的 AABB，并用扫描线剪枝\n"
        L"把两两比较降到接近 O(n log n)。\n\n"
        L"适用：Adobe Illustrator 2023 (27.x) / 64 位 AIP\n"
        L"参数会记录在 HKEY_CURRENT_USER\\Software\\AI Smart Group\n\n"
        L"日志：%TEMP%\\AiSmartGroup.log",
        L"关于 兰雅智能群组", MB_OK | MB_ICONINFORMATION);
    return kNoErr;
}
