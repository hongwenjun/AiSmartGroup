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
#include "BezierBounds.h"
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

    static const unsigned long long kCap = 4ull * 1024 * 1024;   // 4 MB 上限

    const std::wstring path = SGLogPathW();

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"ab") != 0 || !f) return;

    // 文件超限就轮转成 .old：回调死循环之类的情况会把日志刷到几十 MB
    // （v1.2.5 之前那次刷了 4.4 万行），磁盘和打开速度都受影响。
    if (std::ftell(f) >= static_cast<long>(kCap)) {
        std::fclose(f);
        f = nullptr;
        const std::wstring oldPath = path + L".old";
        ::MoveFileExW(path.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (_wfopen_s(&f, path.c_str(), L"ab") != 0 || !f) return;
    }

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

// 面板调用时（summary != nullptr）不弹框，把话写进状态区；
// 菜单调用时（summary == nullptr）照旧弹框。
void SGTell(std::wstring* summary, const wchar_t* fmt, ...)
{
    wchar_t buf[1024] = { 0 };
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);

    if (summary) {
        *summary = buf;
        return;
    }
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
// 判定办法：数一下“直接子对象里有几个命中（自己被选中，或它下面有被选中的后代）”。
// 命中数 < 直接子对象数 → 局部选择；全部命中 → 整个容器被选中。
// 注意不能拿“所有层级的被选后代数”去比：子群组很多时它很容易 >= 直接子对象数，
// 嵌套场景下就会把局部选择误判成整组（v1.2.2 修的就是这个）。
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

            // 直接子对象里有几个“命中”：自己就被选中，或者它下面有被选中的后代。
            // 只有“命中数 == 直接子对象数”才算整个容器被选中。
            //
            // v1.2.2 修的 bug：以前是拿“所有层级的被选后代数”和“直接子对象数”比。
            // 群组下有 2 个子群组、各 20 个叶子时，白箭头框选子群组 A 里的 15 个叶子
            // 会得到 desc=15 >= kids=2，于是被判成“整组选中”，展开成 2 个子群组，
            // 40 个对象全部重排 —— 又把没选中的东西动了。
            // 命中数只数“直接子对象”这一层，嵌套多深都不会再算错。
            std::unordered_set<AIArtHandle> hitKids;
            for (AIArtHandle a : desc) {
                // 从被选对象往上爬，找到它所属的那个直接子对象
                AIArtHandle kid  = a;
                AIArtHandle up   = nullptr;
                int         guard = 0;
                while (guard++ < 4096 &&
                       sAIArt->GetArtParent(kid, &up) == kNoErr && up && up != cur) {
                    kid = up;
                }
                if (up == cur) hitKids.insert(kid);
            }
            const int hitCount = (int)hitKids.size();

            if (hitCount > 0 && hitCount < (int)kids.size()) {
                // ---- 局部选择：只处理被显式选中的那几个，绝不碰容器里其它对象 ----
                const std::unordered_set<AIArtHandle> descSet(desc.begin(), desc.end());
                std::vector<AIArtHandle> picked;
                for (AIArtHandle a : desc) {
                    if (!SGHasSelectedAncestor(a, descSet))
                        picked.push_back(a);
                }
                if (picked.empty()) break;

                items = picked;
                if (info) {
                    info->fromGroup      = true;
                    info->insideGroup    = true;
                    info->groupRoot      = cur;
                    info->selectedInside = (int)picked.size();
                }
                SGLog("selection: partial inside %s %p -> %d object(s) "
                      "(selected descendants=%d, children=%d, hit children=%d)",
                      SGContainerName(cur), (void*)cur,
                      (int)picked.size(), (int)desc.size(), (int)kids.size(), hitCount);

                // 只挑出“一个子容器”时（比如只选了子群组 A 里的几个叶子，
                // 而选择集里带着 A 自己），继续钻进去看 A 内部哪些叶子被选中；
                // 否则这一层会把 A 整组的框算进来，等于又把没选的叶子带上了。
                // 其它情况（多个对象 / 叶子）到此为止。
                if (!(items.size() == 1 && SGIsContainerArt(items[0]))) break;
                ++depth;    // 往下钻一层也计深度，防止极端嵌套时死循环
                continue;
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
//   ⓪ 子树里有辅助线                      自己按路径几何算（v1.0.6）：
//                                        贝塞尔真实极值 + 子对象并集，见下面
//                                        “辅助线（Guide）对象的外框”一节。
//                                        SDK 的框对辅助线口径不一致，量出来会错。
//   ① kVisibleBounds                     蒙板裁剪 + 含辅助线（普通对象）
//                                        且对“剪切蒙版组”再用蒙板自己的框兜一道：
//                                        可见框比蒙板框还大就取交集（见 SGClipMaskRect）
//   ② kControlBounds                     可见框为空时退到几何框（忽略蒙板/描边）
//   ③ GetArtBounds                       最后的兼容兜底
//----------------------------------------------------------------------------

// 取框过程中各条路径用了几次（写进统计框和日志，方便确认规则真的生效）
struct SGRectStats {
    int visible       = 0;   // ① 蒙板可见边界
    int control       = 0;   // ② 几何边界兜底（可见框为空）
    int legacy        = 0;   // ③ 老接口兜底
    int guideGeometry = 0;   // ⓪ 含辅助线 → 按路径几何自己算的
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
// v1.2.2 修的 bug：以前先对“群组自己”查 kArtIsClipMask 做门槛，但 AIArt.h:245
// 写得很清楚 —— 这个标志“can only be set on paths, compound paths, and text frame
// objects, and only if the object is already contained within a clip group”（
// AIGroup.h 也要求“用 AIArtSuite::GetArtUserAttr() 判断组成员里谁是蒙板”），
// 所以群组上查它恒为 0，函数总在第一行就 return false，下面这段兜底从来没跑过。
// 现在不再对群组做属性门槛：是不是剪切蒙版组，直接看直接子对象里有没有带
// kArtIsClipMask 的成员 —— 有就是，没有就不是。
//
// 多个蒙板时取交集；蒙板数量、命中次数都会写日志。
//----------------------------------------------------------------------------
bool SGClipMaskRect(AIArtHandle art, sg::Rect& out, int* maskCount = nullptr)
{
    if (!sAIArt || !art || !SGIsGroupArt(art)) return false;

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

//----------------------------------------------------------------------------
// 辅助线（Guide）对象的外框
//
// v1.1.0 修掉的 bug：客户把矩形、圆、路径（甚至整组）用“建立辅助线”
// （View > Guides > Make Guides / Ctrl+5）转成辅助线后，插件量出来的尺寸不对。
//
// 原因：转成辅助线之后它还是 kPathArt —— AIPath.h 的原文是
//   “Some paths are also used as guides. In all other respects they are paths,
//    with the same contents and attributes.”
// 但边界接口对辅助线的口径不一致：
//   · kVisibleBounds 认为辅助线“没有画东西”，常常给回一个空框；
//   · 退到 kControlBounds 又会把描边/效果算进去，或者干脆沿用旧缓存，
//     于是框会偏大、偏小、甚至偏成 0 —— 这三种都表现为“尺寸不对”。
//
// 用户眼里的“辅助线大小”就是那条线的几何范围（辅助线没有填充、
// 屏幕上用 1px 细线画）。所以这里不再问 SDK 要框，而是自己按路径段算：
//   · 三次贝塞尔用真实极值（解 B'(t)=0），不是控制点包围盒 ——
//     圆、椭圆、弧都不会被放大；
//   · 组 / 复合路径递归到叶子取并集；
//   · 非路径叶子（文字、位图、符号…）没有几何数据，退回 SDK 边界，
//     保证“一组里既有辅助线又有图片”时不会漏掉图片。
//
// 是不是辅助线用 AIPathSuite::GetPathGuide() 判定 —— 那是官方接口，
// 对“物件转成的辅助线”同样返回 true。
//----------------------------------------------------------------------------

// 一条路径是不是辅助线：1 = 是，0 = 不是，-1 = 问不出来（套件缺失/不是路径）
int SGPathGuideFlag(AIArtHandle path)
{
    if (!sAIPath || !path || !sAIPath->GetPathGuide) return -1;

    AIBoolean isGuide = false;
    if (sAIPath->GetPathGuide(path, &isGuide) != kNoErr) return -1;
    return isGuide ? 1 : 0;
}

// 这棵子树里有没有辅助线：1 = 有，0 = 没有，-1 = 看不出来
// 群组里“只有辅助线”的情况（用户把整组转成辅助线）也能被认出来。
int SGArtGuideState(AIArtHandle art, int depth = 0)
{
    if (!sAIArt || !art || depth > 16) return -1;

    short type = kUnknownArt;
    if (sAIArt->GetArtType(art, &type) != kNoErr) return -1;

    if (type == kPathArt) return SGPathGuideFlag(art);

    std::vector<AIArtHandle> kids;
    SGCollectChildren(art, kids);
    if (kids.empty())
        return (type == kCompoundPathArt) ? SGPathGuideFlag(art) : 0;

    bool any = false;
    for (AIArtHandle k : kids) {
        if (SGArtGuideState(k, depth + 1) == 1) { any = true; break; }
    }
    return any ? 1 : 0;
}

// 把一个矩形并进 acc（any 标记 acc 是否已经有值）
inline bool SGUnionRect(sg::Rect& acc, bool& any, const sg::Rect& r)
{
    if (sg::Width(r) < 0.0 || sg::Height(r) < 0.0) return false;
    sg::bez::UnionPoint(acc, any, r.left,  r.bottom);
    sg::bez::UnionPoint(acc, any, r.right, r.top);
    return true;
}

// 一条路径的几何外框（AI 坐标，单位 pt）
bool SGPathGeometryRect(AIArtHandle path, sg::Rect& out)
{
    if (!sAIPath || !path) return false;

    ai::int16 count = 0;
    if (sAIPath->GetPathSegmentCount(path, &count) != kNoErr || count <= 0) return false;

    std::vector<AIPathSegment> seg(static_cast<size_t>(count));
    if (sAIPath->GetPathSegments(path, 0, count, seg.data()) != kNoErr) return false;

    AIBoolean closed = false;
    const bool isClosed = (sAIPath->GetPathClosed(path, &closed) == kNoErr) && closed;

    sg::Rect acc;
    bool any = false;

    // 端点（也覆盖只有一个点的退化路径）
    for (ai::int16 i = 0; i < count; ++i)
        sg::bez::UnionPoint(acc, any, seg[i].p.h, seg[i].p.v);

    // 每段三次贝塞尔：端点 + B'(t)=0 处的极值（精确，不是控制点包围盒）
    const ai::int16 last = isClosed ? count : static_cast<ai::int16>(count - 1);
    for (ai::int16 i = 0; i < last; ++i) {
        const AIPathSegment& s0 = seg[i];
        const AIPathSegment& s1 = seg[(i + 1) % count];

        sg::bez::AddSegment(acc, any,
                            s0.p.h,   s0.p.v,
                            s0.out.h, s0.out.v,
                            s1.in.h,  s1.in.v,
                            s1.p.h,   s1.p.v);
    }

    if (!any) return false;
    sg::Normalize(acc);
    out = acc;
    return true;
}

// 非路径叶子的边界（文字、位图、符号、网格…）
// 路径一律不在这里兜：路径的框由几何算，算不出来（比如选项要求跳过辅助线）
// 就表示这个叶子不参与，不能又退回 SDK 把辅助线算回来。
bool SGLeafSdkBounds(AIArtHandle art, sg::Rect& out)
{
    short type = kUnknownArt;
    if (sAIArt->GetArtType(art, &type) == kNoErr && type == kPathArt) return false;

    if (SGTryArtBounds(art, kVisibleBounds, out) && !SGIsEmptyRect(out)) return true;
    if (SGTryArtBounds(art, kControlBounds, out) && !SGIsEmptyRect(out)) return true;
    return false;
}

// 几何外框：路径取贝塞尔极值，容器取子对象并集。
// includeGuides = false 时跳过辅助线叶子（等于选项里“不计入辅助线”）。
bool SGGeometryRect(AIArtHandle art, sg::Rect& out, bool includeGuides, int depth = 0)
{
    if (!sAIArt || !art || depth > 16) return false;

    short type = kUnknownArt;
    if (sAIArt->GetArtType(art, &type) != kNoErr) return false;

    if (type == kPathArt) {
        if (!includeGuides && SGPathGuideFlag(art) == 1) return false;
        return SGPathGeometryRect(art, out);
    }

    std::vector<AIArtHandle> kids;
    SGCollectChildren(art, kids);
    if (kids.empty()) return false;      // 文字/位图这类没有路径段可走

    sg::Rect acc;
    bool any = false;

    for (AIArtHandle k : kids) {
        sg::Rect kr;
        if (SGGeometryRect(k, kr, includeGuides, depth + 1)) {
            SGUnionRect(acc, any, kr);
        } else if (SGLeafSdkBounds(k, kr)) {
            SGUnionRect(acc, any, kr);   // 叶子不是路径，退回 SDK 框
        }
    }

    if (!any) return false;
    sg::Normalize(acc);
    out = acc;
    return true;
}

// 取外框（AI 坐标：Y 向上，单位 pt）。stats 可为 nullptr。
bool SGGetArtRect(AIArtHandle art, sg::Rect& r, SGRectStats* stats = nullptr)
{
    if (!sAIArt || !art) return false;

    // ---- ⓪ 含辅助线：自己按路径几何算（SDK 对辅助线的框不可靠，见上面注释）----
    if (SGArtGuideState(art) == 1) {
        short type = kUnknownArt;
        const bool selfIsGuide =
            (sAIArt->GetArtType(art, &type) == kNoErr && type == kPathArt &&
             SGPathGuideFlag(art) == 1);

        // 对象自己就是辅助线时一定要量它；容器才看“辅助线计入外框”这个选项
        const bool includeInGeometry = selfIsGuide ? true : gOptions.includeGuides;

        sg::Rect geo;
        if (SGGeometryRect(art, geo, includeInGeometry) && !SGIsEmptyRect(geo)) {
            // 万一这个对象同时还是剪切蒙版组（辅助线 + 蒙板混用），
            // 几何并集会忽略蒙板，这里再用蒙板自己的框收一道，避免框偏大。
            {
                int      masks = 0;
                sg::Rect mask;
                if (SGClipMaskRect(art, mask, &masks) && !SGRectContains(mask, geo)) {
                    const sg::Rect clipped = SGRectIntersect(geo, mask);
                    if (!SGIsEmptyRect(clipped)) {
                        geo = clipped;
                        if (stats) ++stats->maskClipped;
                    }
                }
            }

            r = geo;
            if (stats) { ++stats->guideGeometry; ++stats->guideAffected; }

            // 把 SDK 的三种口径也记一行，以后再有偏差能直接定位
            sg::Rect vb, nb, cb;
            const bool hasVb = SGTryArtBounds(art, kVisibleBounds, vb);
            const bool hasNb = SGTryArtBounds(art, kVisibleBounds | kExcludeGuideBounds, nb);
            const bool hasCb = SGTryArtBounds(art, kControlBounds, cb);
            SGLog("bounds: art %p guide geometry [%.3f,%.3f,%.3f,%.3f] "
                  "(sdk visible=%d[%.3f,%.3f,%.3f,%.3f] noguide=%d[%.3f,%.3f,%.3f,%.3f] "
                  "control=%d[%.3f,%.3f,%.3f,%.3f] self=%d)",
                  (void*)art, geo.left, geo.bottom, geo.right, geo.top,
                  hasVb ? 1 : 0, vb.left, vb.bottom, vb.right, vb.top,
                  hasNb ? 1 : 0, nb.left, nb.bottom, nb.right, nb.top,
                  hasCb ? 1 : 0, cb.left, cb.bottom, cb.right, cb.top,
                  selfIsGuide ? 1 : 0);
            return true;
        }

        SGLog("bounds: art %p has guide(s) but no path geometry, fall back to SDK",
              (void*)art);
    }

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

    // ---- ①.5 可见框为空：可能是只装着辅助线的容器 / 复合路径，
    //      先按路径几何自己算一次（比 kControlBounds 更接近用户看到的范围）----
    {
        sg::Rect geo;
        if (SGGeometryRect(art, geo, gOptions.includeGuides) && !SGIsEmptyRect(geo)) {
            r = geo;
            if (stats) ++stats->guideGeometry;
            SGLog("bounds: art %p visible bounds empty -> own geometry [%.3f,%.3f,%.3f,%.3f]",
                  (void*)art, geo.left, geo.bottom, geo.right, geo.top);
            return true;
        }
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
// v1.2.7：“完成后选中结果”是固定行为（那个开关已从面板删掉），跑完总是选中结果。
void SGSetResultSelection(const std::vector<AIArtHandle>& allSelected,
                          const std::vector<AIArtHandle>& results)
{
    if (!sAIArt) return;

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

// 图层根：GetFirstArtOfLayer() 给的不是“这一层第一个对象”，而是
// **装这一层所有对象的那个容器**（SDK 原话：the group that contains all of the art
// in that layer）。要让对象落到某一层的最底下，就是往这个容器里 kPlaceInsideOnBottom。
AIArtHandle SGLayerRoot(AILayerHandle layer)
{
    AIArtHandle root = nullptr;
    if (!sAIArt || !layer) return nullptr;
    if (sAIArt->GetFirstArtOfLayer(layer, &root) != kNoErr) return nullptr;
    return root;
}

// 取一个对象在“自己所在图层”里的层级键：{顶层序号, 外层组内序号, …, 自身序号}，
// 统一按“前 -> 后”编号（0 = 最前面/最上面）。
//
// v1.2.8：原来这里用 ArtSetSuite::LayerArtSet() 的序号，可那个函数**没写顺序**，
// 实测拿到的序号方向是反的（后面的大、前面的小），和兄弟链方向不一致 ——
// 跨图层合并时 deepKey 一倒，"底层的对象"就被当成"最前面的"先塞进去，
// 于是合并后它们跑到了上层对象上面。现在两边统一只认兄弟链：
// GetArtFirstChild/GetArtSibling 的方向是 SDK 明确写死的
// （AIArt.h：Before = above or in front in the paint order）。
template <class CacheFn>
void SGZKeyOf(AIArtHandle art, AIArtHandle layerRoot,
              std::vector<int>& key, CacheFn cache)
{
    key.clear();
    if (!sAIArt || !art) { key.push_back(0); return; }

    AIArtHandle cur = art;
    int guard = 0;
    while (cur && cur != layerRoot && guard++ < 64) {
        AIArtHandle par = nullptr;
        if (sAIArt->GetArtParent(cur, &par) != kNoErr || !par) break;

        const std::unordered_map<AIArtHandle, int>& m = cache(par);
        const auto f = m.find(cur);
        key.push_back((f == m.end()) ? 0x7fffffff : f->second);
        cur = par;
    }
    std::reverse(key.begin(), key.end());
    if (key.empty()) key.push_back(0);
}

bool SGKeyLess(const std::vector<int>& a, const std::vector<int>& b)
{
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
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

//------------------------------ 分组 ---------------------------------------

struct SGItem {
    AIArtHandle      art   = nullptr;
    AILayerHandle    layer = nullptr;
    AIArtHandle      parent = nullptr;   // 所在群组；顶层对象为 nullptr（父级是图层）
    sg::Rect         rect;
    std::vector<int> zKey;               // 层级键：0 = 最前面（最上层），逐层兄弟序号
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

//----------------------------------------------------------------------------
// 多图层合并（v1.2.3）
//
// 背景：Illustrator 里一个群组只能属于一个图层（组就是图层的子容器），
// ReorderArt 也只能在同一个父容器内换位。所以"跨图层的对象分成同一组"这件事，
// 结构上只有一条路：先把它们搬到同一个图层。这会改掉图层归属和上下顺序，
// 所以默认不自己动，先问一句（见 SGOptions::mergeLayers）。
//----------------------------------------------------------------------------

// 图层树的先序排名：0 = 最上面那一层（含子图层，顺序和图层面板一致）
void SGRankLayers(std::map<AILayerHandle, int>& rank)
{
    rank.clear();
    if (!sAILayer) return;

    AILayerHandle l = nullptr;
    if (sAILayer->GetFirstLayer(&l) != kNoErr || !l) return;

    int i = 0;
    int guard = 0;
    while (l && guard++ < 20000) {
        rank[l] = i++;
        AILayerHandle next = nullptr;
        if (sAILayer->GetNextPreorderLayer(l, &next) != kNoErr || !next) break;
        l = next;
    }
}

std::wstring SGLayerTitle(AILayerHandle layer)
{
    if (!sAILayer || !layer) return L"（未知图层）";
    ai::UnicodeString t;
    if (sAILayer->GetLayerTitle(layer, t) != kNoErr) return L"（未知图层）";

    std::wstring out;
    for (ASUnicode c : t.as_ASUnicode()) out.push_back(static_cast<wchar_t>(c));
    return out;
}

// 日志里的中文/图层名要显式转成 UTF-8：
// 直接往 printf 的 %ls 里塞宽字符会走 C 运行时的 locale 转换，
// 默认 "C" locale 遇到中文就整行格式化失败（日志里那几行一直是空白的）。
std::string SGU8(const std::wstring& w)
{
    if (w.empty()) return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                        nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string s(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                          &s[0], n, nullptr, nullptr);
    return s;
}

// 这个对象是不是在“真正的群组”里（而不是图层的顶层）。
// 注意：GetArtParent() 对图层里的顶层对象返回的是**图层组**，不是 nullptr ——
// v1.2.3 用 `if (parent) continue` 判断“组内对象”，结果把所有对象都当成组内的，
// 一个都不搬，merge 从来没执行过。判据必须是「父级不是图层组」。
bool SGInsideRealGroup(AIArtHandle art)
{
    if (!sAIArt || !art) return false;
    AIArtHandle parent = nullptr;
    if (sAIArt->GetArtParent(art, &parent) != kNoErr || !parent) return false;
    return !SGIsLayerGroup(parent);
}

// 对象是否处在剪切蒙板组里（沿着祖先链，任何一层的子对象里有 kArtIsClipMask 成员）。
// 这类对象被搬出原组等于蒙板失效，跨层合并时必须原样留着。
bool SGInsideClipGroup(AIArtHandle art)
{
    if (!sAIArt || !art) return false;

    AIArtHandle parent = nullptr;
    if (sAIArt->GetArtParent(art, &parent) != kNoErr || !parent) return false;

    int guard = 0;
    while (parent && guard++ < 256) {
        AIArtHandle kid = nullptr;
        if (sAIArt->GetArtFirstChild(parent, &kid) == kNoErr && kid) {
            AIArtHandle cur = kid;
            int g = 0;
            while (cur && g++ < 100000) {
                ai::int32 attr = 0;
                if (sAIArt->GetArtUserAttr(cur, kArtIsClipMask, &attr) == kNoErr &&
                    (attr & kArtIsClipMask)) {
                    return true;
                }
                AIArtHandle next = nullptr;
                if (sAIArt->GetArtSibling(cur, &next) != kNoErr) break;
                cur = next;
            }
        }
        AIArtHandle up = nullptr;
        if (sAIArt->GetArtParent(parent, &up) != kNoErr) break;
        parent = up;
    }
    return false;
}

// 把 moveIdx 里的对象按原上下顺序搬到 target 图层的**底部**。
//   · v1.2.6 起**群组内的对象也搬**：从原群组/子图层里提到目标图层，原容器可能变空。
//     （v1.2.3 ~ v1.2.5 只搬 `parent == nullptr` 的，而 AI 顶层对象的 parent 是图层组，
//       于是可搬集合恒为空，确认框都没弹过 —— 这就是“跨图层群组一直失效”的根因。）
//   · 剪切蒙板组的成员除外：搬走等于蒙板失效，留在原图层按层单独分组；
//   · 目标层选的是“这些图层里最上面的一层”，所以被搬的对象原本都在它的后面 ——
//     必须落到目标层**所有内容的下边**，目标层原有内容的上下关系才一点不变。
//   · 被搬对象之间的次序：先按图层从上到下、同层内按前后排队，再依次塞进去。
//
// v1.2.8 改了两处，都是 v1.2.7「底层对象跑到上层对象上面」的原因：
//   1) 排序键换了方向：原来用 LayerArtSet() 的序号当“顶层序号”，这个函数的顺序
//      SDK 没保证，实测是反的（后面的大），于是本来在最下面的对象排到了最前面；
//      现在统一用兄弟链（GetArtFirstChild/GetArtSibling，SDK 写明 Before = 前面），
//      和建组那边用的是同一套方向。
//   2) 插入方式换了：原来第一下用 kPlaceBelow 挂在一个“锚点”上，而
//      GetFirstArtOfLayer() 拿到的其实是**图层容器**而不是最后一个对象，
//      等于把对象挂在一个容器上，落点由 AI 自己解释 —— 实测会跑到该层顶部。
//      现在每个对象都 kPlaceInsideOnBottom 进图层容器：谁后放谁就更靠下，
//      按“前 -> 后”的顺序放一遍，正好还原原来的上下关系，也不依赖任何锚点。
//   · 每个都问一次 GetLayerOfArt 确认真的进了目标层（跨层 ReorderArt 可能静默失败），
//     没成功就留在原图层。
// items 里的 layer / parent 会跟着更新。返回成功搬动的个数。
int SGMergeToLayer(std::vector<SGItem>& items,
                   const std::vector<int>& moveIdx,
                   AILayerHandle target,
                   const std::map<AILayerHandle, int>& layerRank)
{
    if (moveIdx.empty() || !sAIArt || !target) return 0;

    AIArtHandle targetRoot = SGLayerRoot(target);
    if (!targetRoot) {
        SGLog("merge: layer %p has no root container, skip merging", (void*)target);
        return 0;
    }

    // 兄弟链缓存：同一个父容器只枚举一次
    std::unordered_map<AIArtHandle, std::unordered_map<AIArtHandle, int>> sibOrder;
    auto siblingIndex = [&](AIArtHandle parent) -> const std::unordered_map<AIArtHandle, int>& {
        auto f = sibOrder.find(parent);
        if (f == sibOrder.end()) {
            std::unordered_map<AIArtHandle, int> m;
            SGSiblingOrderMap(parent, m);
            f = sibOrder.emplace(parent, std::move(m)).first;
        }
        return f->second;
    };

    // 每个对象在自己图层里的层级键（前 -> 后）。搬之前算，搬完就查不到了。
    std::map<int, std::vector<int>> zKey;
    for (int idx : moveIdx) {
        std::vector<int> key;
        SGZKeyOf(items[idx].art, SGLayerRoot(items[idx].layer), key, siblingIndex);
        zKey[idx] = std::move(key);
    }

    auto rankOf = [&layerRank](AILayerHandle l) {
        const auto f = layerRank.find(l);
        return (f == layerRank.end()) ? 0x7fffffff : f->second;
    };

    // 队列：图层序小的（靠上）排前面，同层内层级键小的（靠前）排前面。
    std::vector<int> seq(moveIdx);
    std::stable_sort(seq.begin(), seq.end(), [&](int a, int b) {
        const int ra = rankOf(items[a].layer);
        const int rb = rankOf(items[b].layer);
        if (ra != rb) return ra < rb;
        return SGKeyLess(zKey[a], zKey[b]);
    });

    // 依次“放进目标图层最底部”：先放的在上面，后放的压到它下面。
    auto placeAll = [&]() -> int {
        int n = 0;
        for (int idx : seq) {
            AIArtHandle art = items[idx].art;
            const ASErr e = sAIArt->ReorderArt(art, kPlaceInsideOnBottom, targetRoot);

            AILayerHandle now = nullptr;
            const bool ok = (e == kNoErr) &&
                            sAIArt->GetLayerOfArt(art, &now) == kNoErr && now == target;
            if (!ok) {
                SGLog("merge: art %p -> layer %p failed (err=%d, ended in %p), keep as is",
                      (void*)art, (void*)target, (int)e, (void*)now);
                continue;
            }
            items[idx].layer = target;
            AIArtHandle newParent = nullptr;
            if (sAIArt->GetArtParent(art, &newParent) != kNoErr) newParent = nullptr;
            items[idx].parent = newParent;
            ++n;
        }
        return n;
    };

    const int moved = placeAll();

    // 自检：搬完之后按兄弟链再看一遍 ——
    //   ① 被搬对象之间的先后必须和 seq 一致；
    //   ② 必须全部排在目标层原有对象的后面（原有内容的上下关系一点没动）。
    // 不满足就再放一遍（同一套操作，正常情况下幂等；能救的只有“某次静默失败”），
    // 并把结论写进日志 —— 万一 AI 的跨层重排和文档不符，日志能立刻定位。
    {
        std::unordered_map<AIArtHandle, int> seqIndex;
        seqIndex.reserve(seq.size());
        for (size_t i = 0; i < seq.size(); ++i) seqIndex[items[seq[i]].art] = static_cast<int>(i);

        std::vector<AIArtHandle> order;
        SGCollectChildren(targetRoot, order);          // 前 -> 后

        std::vector<int> seen;                          // 被搬对象的实际顺序（seq 下标）
        int lastStay = -1, firstMove = 0x7fffffff;
        for (size_t i = 0; i < order.size(); ++i) {
            const auto f = seqIndex.find(order[i]);
            if (f != seqIndex.end()) {
                seen.push_back(f->second);
                firstMove = std::min(firstMove, static_cast<int>(i));
            } else {
                lastStay = std::max(lastStay, static_cast<int>(i));
            }
        }

        const bool ordered  = std::is_sorted(seen.begin(), seen.end());
        const bool belowAll = (firstMove == 0x7fffffff) || (firstMove > lastStay);
        const bool complete = (seen.size() == seq.size());      // 有没有对象没搬进来
        if (!ordered || !belowAll || !complete) {
            SGLog("merge: order check FAILED (moved=%d seen=%d ordered=%d belowAll=%d "
                  "complete=%d firstMove=%d lastStay=%d) -> retry",
                  moved, (int)seen.size(), ordered ? 1 : 0, belowAll ? 1 : 0,
                  complete ? 1 : 0, firstMove, lastStay);
            placeAll();

            SGCollectChildren(targetRoot, order);
            seen.clear();
            lastStay = -1; firstMove = 0x7fffffff;
            for (size_t i = 0; i < order.size(); ++i) {
                const auto f = seqIndex.find(order[i]);
                if (f != seqIndex.end()) {
                    seen.push_back(f->second);
                    firstMove = std::min(firstMove, static_cast<int>(i));
                } else {
                    lastStay = std::max(lastStay, static_cast<int>(i));
                }
            }
            SGLog("merge: after retry ordered=%d belowAll=%d complete=%d",
                  std::is_sorted(seen.begin(), seen.end()) ? 1 : 0,
                  ((firstMove == 0x7fffffff) || (firstMove > lastStay)) ? 1 : 0,
                  (seen.size() == seq.size()) ? 1 : 0);
        } else {
            SGLog("merge: order ok (moved=%d, all below layer's own content)", moved);
        }
    }

    return moved;
}

} // namespace

//----------------------------------------------------------------------------
// 智能群组（菜单和面板共用）
//
// summary == nullptr：菜单调用，按用户设置弹统计框
// summary != nullptr：面板调用，结果写进 summary，由面板显示在状态区
//----------------------------------------------------------------------------
ASErr SGRunSmartGroup(bool showDialog, std::wstring* summary)
{
    SGLog("---- 智能群组 start (dialog=%d, panel=%d) ----",
          showDialog ? 1 : 0, summary ? 1 : 0);

    if (!SGCoreSuitesReady()) {
        SGLog("ABORT: core suites missing (art=%p artSet=%p menu=%p)",
              (void*)sAIArt, (void*)sAIArtSet, (void*)sAIMenu);
        SGTell(summary, L"插件没有正确初始化（套件指针为空）。\n\n"
                        L"请先重启 Illustrator；如果还是不行，把日志发我：\n%s",
               SGLogPathW().c_str());
        return kNoErr;
    }

    SGEnsureOptionalSuites();

    // 没有打开的文档时先把话说清楚。
    // 面板里最容易碰上这个：按钮点了没动静，其实只是没文档可处理。
    {
        AIDocumentHandle doc = nullptr;
        if (!sAIDocument || sAIDocument->GetDocument(&doc) != kNoErr || !doc) {
            SGLog("ABORT: no current document (docSuite=%p)", (void*)sAIDocument);
            SGTell(summary, L"没有打开的文档。\n\n"
                            L"请先在 Illustrator 里打开或新建一个文档，再执行。");
            return kNoErr;
        }
    }

    if (showDialog) {
        if (!SGShowOptionsDialog(gOptions)) {
            SGLog("user cancelled the options dialog");
            return kNoErr;   // 用户取消
        }
        SGOptionsSave();
        SGLog("options: tol=%.3f unit=%d report=%d guides=%d merge=%d",
              gOptions.tolerance, gOptions.unit, (int)gOptions.showReport,
              (int)gOptions.includeGuides, gOptions.mergeLayers);
    }

    std::vector<AIArtHandle> selected, allSelected;
    SGSelectionInfo sel;
    ASErr err = SGCollectSelection(selected, allSelected, &sel);
    if (err != kNoErr) {
        SGTell(summary, L"读取选择失败（错误码 %d）。\n\n日志：%s",
               (int)err, SGLogPathW().c_str());
        return err;
    }

    if (selected.size() < 2) {
        if (sel.expandedRoot) {
            SGTell(summary,
                   L"你选中的是 1 个群组/子图层，但里面只有 %d 个可处理的对象，无法再分组。\n\n"
                   L"提示：如果里面其实有多个对象，可能被锁定/隐藏了；\n"
                   L"把容器解开（Ctrl+Shift+G）后重新选择也可以。\n\n日志：%s",
                   (int)selected.size(), SGLogPathW().c_str());
        } else if (sel.insideGroup) {
            SGTell(summary,
                   L"你在群组内部只选中了 %d 个对象，至少需要 2 个。\n\n"
                   L"提示：用直接选择工具（白色箭头）再框选/加选一个，\n"
                   L"或者直接选中整个群组（插件会问你确认）。\n\n日志：%s",
                   (int)selected.size(), SGLogPathW().c_str());
        } else {
            SGTell(summary,
                   L"智能群组至少需要 2 个对象，当前选中 %d 个。\n\n"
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
        SGTell(summary, L"有效对象不足 2 个（可能选到了空群组或单点对象）。\n\n日志：%s",
               SGLogPathW().c_str());
        SGLog("ABORT: only %d usable items", (int)items.size());
        return kNoErr;
    }

    // 整体展开一个大群组时先确认：这种操作一次会动几百个对象，
    // 而用户可能以为自己只选了看得见的那几个（v1.0.2 就是这么出事的）。
    if (sel.expandedRoot && items.size() > 30000) {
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

    // ---- 1.5 跨图层：合并到最上面那一层（v1.2.3 引入，v1.2.6 修好，v1.2.7 起默认执行）----
    // AI 的群组不能跨图层，跨层挨着的对象按图层分开算就永远分不到一组。
    // 要一次分成一组，只能先把对象搬到同一层。v1.2.7 起默认直接合并
    // （gOptions.mergeLayers = 1），搬完后保持它们原来的上下关系 ——
    // 参数设置里仍可改成“先询问”或“按图层分别分组”。
    std::wstring mergedToName;
    bool         mergeFailed = false;      // 用户选了“合并”，但一个都没搬动
    {
        std::vector<int>        movable;          // 可搬的：顶层对象 + 群组/子图层内的对象
        std::set<AILayerHandle> movableLayers;
        int                     inGroup = 0;      // 其中“在真群组里”的数量（会被提出原群组）
        int                     inClip  = 0;      // 剪切蒙板组成员：不动

        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].parent && SGInsideClipGroup(items[i].art)) { ++inClip; continue; }
            if (items[i].parent && SGInsideRealGroup(items[i].art)) ++inGroup;
            movable.push_back(static_cast<int>(i));
            movableLayers.insert(items[i].layer);
        }

        SGLog("layer-merge: items=%d movable=%d in-group=%d clip=%d layers=%d",
              (int)items.size(), (int)movable.size(), inGroup, inClip,
              (int)movableLayers.size());

        if (movableLayers.size() >= 2) {
            // 目标层 = 这些图层里最上面的一层
            std::map<AILayerHandle, int> rank;
            SGRankLayers(rank);

            AILayerHandle target = nullptr;
            int           best   = 0x7fffffff;
            for (AILayerHandle l : movableLayers) {
                const auto f = rank.find(l);
                const int  r = (f == rank.end()) ? 0x7fffffff : f->second;
                if (!target || r < best) { target = l; best = r; }
            }

            int  doMerge = gOptions.mergeLayers;   // 0 问 / 1 合并 / 2 按层分
            bool dontAsk = false;

            if (doMerge == 0 && target) {
                const std::wstring targetName = SGLayerTitle(target);

                // 有群组内对象 / 剪切蒙板对象时补一句，让人知道会发生什么
                std::wstring note;
                if (inGroup > 0) {
                    wchar_t b[256] = { 0 };
                    _snwprintf_s(b, _countof(b), _TRUNCATE,
                        L"\n\n（其中 %d 个在群组/子图层里，会被提到目标图层，原容器可能变空）",
                        inGroup);
                    note += b;
                }
                if (inClip > 0) {
                    wchar_t b[256] = { 0 };
                    _snwprintf_s(b, _countof(b), _TRUNCATE,
                        L"\n\n（剪切蒙板组里的 %d 个对象无法搬动，仍留在原图层）", inClip);
                    note += b;
                }

                wchar_t msg[1200] = { 0 };
                _snwprintf_s(msg, _countof(msg), _TRUNCATE,
                    L"选中的 %d 个对象分布在 %d 个图层里。\n\n"
                    L"Illustrator 的群组不能跨图层：跨层挨着的对象如果按图层分别分组，"
                    L"永远分不到同一组。\n\n"
                    L"要一次分成一组，只能先把它们合并到同一图层：\n"
                    L"    目标图层「%ls」（这些图层里最上面的一层）\n\n"
                    L"合并后会按原来的上下顺序压到该层内容的后面，顺序不变；"
                    L"但这些对象会离开原图层（图层级的不透明度/效果不再作用于它们）。"
                    L"整个操作可以一步撤销。%ls",
                    (int)items.size(), (int)movableLayers.size(), targetName.c_str(),
                    note.c_str());

                const int r = SGAskMultiLayerMerge(msg, &dontAsk);
                if (r == 0) {
                    SGLog("ABORT: cancelled at multi-layer prompt");
                    return kNoErr;
                }
                doMerge = (r == 1) ? 1 : 2;
                if (dontAsk) {
                    gOptions.mergeLayers = doMerge;
                    SGOptionsSave();
                    SGLog("multi-layer: user picked '%s' and asked not to be asked again",
                          (doMerge == 1) ? "merge" : "per-layer");
                }
            }

            if (doMerge == 1 && target) {
                std::vector<int> moveIdx;
                for (int idx : movable) {
                    if (items[idx].layer != target) moveIdx.push_back(idx);
                }

                SGSetUndoText("兰雅智能群组（合并图层）");
                const int moved = SGMergeToLayer(items, moveIdx, target, rank);
                if (moved > 0) mergedToName = SGLayerTitle(target);
                if (moved == 0 && !moveIdx.empty()) mergeFailed = true;

                const std::string targetU8 = SGU8(SGLayerTitle(target));
                SGLog("multi-layer: %d layer(s), target=%p \"%s\", candidates=%d moved=%d "
                      "(in-group=%d clip-skipped=%d)",
                      (int)movableLayers.size(), (void*)target, targetU8.c_str(),
                      (int)moveIdx.size(), moved, inGroup, inClip);
            }
        } else if (movableLayers.size() == 1 && inClip > 0) {
            SGLog("multi-layer: only %d layer, %d clip-mask object(s) left as is",
                  (int)movable.size(), inClip);
        }
    }

    // ---- 2. 按图层分桶 + 计算绘制顺序（前 -> 后，序号 0 = 最上层）----
    // v1.2.8：统一走兄弟链（SGZKeyOf）。原来这里对“全是顶层对象”的桶用
    // LayerArtSet() 的顺序，对群组内的用兄弟链 —— 两套方向不一致，
    // 混在一起排出来的顺序就会翻。现在只有一套，和合并那边完全一致。
    // 搬过图层之后这里必须重算，所以整段包成 lambda。
    std::map<AILayerHandle, std::vector<int>> byLayer;
    auto computeOrder = [&]() {
        byLayer.clear();
        for (size_t i = 0; i < items.size(); ++i)
            byLayer[items[i].layer].push_back(static_cast<int>(i));

        std::map<AIArtHandle, std::unordered_map<AIArtHandle, int>> siblingOrder;
        auto siblingIndex = [&](AIArtHandle parent) -> const std::unordered_map<AIArtHandle, int>& {
            auto f = siblingOrder.find(parent);
            if (f == siblingOrder.end()) {
                std::unordered_map<AIArtHandle, int> m;
                SGSiblingOrderMap(parent, m);
                f = siblingOrder.emplace(parent, std::move(m)).first;
                SGLog("group %p: sibling order of %d child(ren)", (void*)parent, (int)f->second.size());
            }
            return f->second;
        };

        for (size_t i = 0; i < items.size(); ++i) {
            SGItem& it = items[i];
            SGZKeyOf(it.art, SGLayerRoot(it.layer), it.zKey, siblingIndex);
        }

        for (auto& kv : byLayer) {
            SGLog("layer %p: %d item(s)", (void*)kv.first, (int)kv.second.size());
            std::stable_sort(kv.second.begin(), kv.second.end(),
                             [&](int a, int b) { return SGKeyLess(items[a].zKey, items[b].zKey); });
        }
    };
    computeOrder();

    // 把 members 按原绘制顺序（前 -> 后）排好，建组时再倒着插进群组
    auto sortByPaintOrder = [&](std::vector<int>& members) {
        std::stable_sort(members.begin(), members.end(),
                         [&](int a, int b) { return SGKeyLess(items[a].zKey, items[b].zKey); });
    };

    const double tolerance = gOptions.ToleranceInPoints();
    const auto   tStart    = std::chrono::high_resolution_clock::now();

    // ---- 3. 聚类 ----
    // v1.2.7：「只在同一图层内群组」这个开关删掉了，改由“对象实际落在几层”自动决定：
    //   · 都进同一层了（跨层合并成功，或本来就只有一层）→ 全局聚类，
    //     跨层原本挨着的对象才能真正进同一个簇；
    //   · 仍分散在多层（mergeLayers=2、或者有剪切蒙板对象搬不动）→ 逐层独立聚类。
    //     注意不能在这种情况用全局聚类：A 在图层1、B 在图层2、C 在图层1，
    //     A 挨着 B、B 挨着 C 但 A 不挨着 C，全局聚类会顺着 B 把 A、C 串成一簇，
    //     拆层之后就成了一个“隔着一段距离的组”。
    sg::ClusterStats stats;
    std::vector<std::vector<int>> clusters;

    std::set<AILayerHandle> layersNow;
    for (const SGItem& it : items) layersNow.insert(it.layer);

    if (layersNow.size() <= 1) {
        std::vector<sg::Rect> rects;
        rects.reserve(items.size());
        for (const SGItem& it : items) rects.push_back(it.rect);
        clusters = sg::ClusterRects(rects, tolerance, &stats);
        SGLog("cluster: global (all %d item(s) in one layer)", (int)items.size());
    } else {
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
        SGLog("cluster: per-layer (%d item(s) still spread over %d layer(s))",
              (int)items.size(), (int)layersNow.size());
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
    SGSetResultSelection(allSelected, results);
    if (sAIDocument) {
        // 建组改了结构：先让 AI 重算缓存的图稿属性（外框/选中态），再重绘。
        // 少了 SyncDocument，面板里跑完偶尔会看到旧外框，像"没动静"。
        sAIDocument->SyncDocument();
        sAIDocument->RedrawDocument();
    }

    const auto tEnd = std::chrono::high_resolution_clock::now();
    const double msCluster = std::chrono::duration<double, std::milli>(tClustered - tStart).count();
    const double msTotal   = std::chrono::duration<double, std::milli>(tEnd - tStart).count();

    const std::string mergeU8 = mergedToName.empty() ? std::string("-") : SGU8(mergedToName);
    SGLog("done: items=%d groups=%d solo=%d split=%d failed=%d tolPt=%.3f ms=%.1f "
          "merge=%s "
          "bounds[visible=%d control=%d legacy=%d guideGeo=%d guideAffected=%d maskClipped=%d includeGuides=%d]",
          (int)items.size(), groupCount, soloCount, splitCount, failCount,
          tolerance, msTotal, mergeU8.c_str(),
          bstats.visible, bstats.control, bstats.legacy,
          bstats.guideGeometry, bstats.guideAffected, bstats.maskClipped,
          gOptions.includeGuides ? 1 : 0);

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
                     L"含辅助线的 %d 个对象按路径几何算，%d 个的外框因辅助线而变大%s",
                     gOptions.includeGuides ? L"计入" : L"不计入",
                     bstats.guideGeometry, bstats.guideAffected, tail);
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

    // 搬过图层一定要说清楚：用户的图层归属被改了，得知道改到了哪一层
    if (!mergedToName.empty()) {
        wchar_t mergeNote[256] = { 0 };
        _snwprintf_s(mergeNote, _countof(mergeNote), _TRUNCATE,
                     L"\n图层：跨图层的对象已按原上下顺序合并到「%ls」的底部再分组（可一步撤销）。",
                     mergedToName.c_str());
        wcsncat_s(selNote, _countof(selNote), mergeNote, _TRUNCATE);
    } else if (mergeFailed) {
        wcsncat_s(selNote, _countof(selNote),
                  L"\n图层：没能把对象搬到同一图层（ReorderArt 失败），"
                  L"这次仍按图层分别分组，详见日志。",
                  _TRUNCATE);
    }

    // 出问题的时候一定要说话 —— 不能因为用户关了“显示统计”就一片沉默
    // 面板调用（summary != nullptr）时不弹框，结果走状态区。
    const bool mustReport = (summary == nullptr) &&
                            (gOptions.showReport || groupCount == 0 ||
                             failCount > 0 || splitCount > 0);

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

    // 面板用：压缩成 2~3 行，塞进状态区
    if (summary) {
        if (groupCount == 0 && failCount == 0) {
            *summary = L"没有找到互相重叠的对象。\n容差调大一点（比如 1~3 mm）再试一次。";
        } else if (groupCount == 0 && failCount > 0) {
            wchar_t b[256] = { 0 };
            _snwprintf_s(b, _countof(b), _TRUNCATE,
                         L"%d 组创建失败，已回滚。\n详情见日志（面板右上角菜单→打开日志文件）。", failCount);
            *summary = b;
        } else {
            wchar_t b[512] = { 0 };
            _snwprintf_s(b, _countof(b), _TRUNCATE,
                         L"%d 个对象 → %d 组 · %d 个单独\n"
                         L"容差 %.2f %s · 辅助线 %d · %.1f ms%s",
                         (int)items.size(), groupCount, soloCount,
                         gOptions.tolerance, unitName,
                         bstats.guideGeometry, msTotal,
                         (failCount > 0) ? L"\n有群组创建失败，详见日志。" : L"");
            *summary = b;
        }
    }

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
