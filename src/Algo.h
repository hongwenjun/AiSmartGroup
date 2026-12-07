//----------------------------------------------------------------------------
// Algo.h  --  “方框群组”核心算法（纯 C++，不依赖 Illustrator SDK）
//
// 对应 CorelDRAW 版 boxAutoGroup.cpp 里的 Box_AutoGroup / BoxGrouping：
//   1) 取每个对象的轴对齐外框（AABB）
//   2) 按容差 exp 向外扩张（exp>0）或向内收缩（exp<0）
//   3) 两两做 AABB 相交测试，相交则 Union-Find 合并
//   4) 按根节点归并成若干组
//
// 本实现在第 3 步上做了优化：原始版本是 O(n^2) 全量两两比较，
// 这里先按 left 排序做扫描线剪枝，只比较 x 区间可能相交的对象对，
// 平均复杂度接近 O(n log n)，几万个对象也不至于卡住。
//----------------------------------------------------------------------------
#ifndef SG_ALGO_H
#define SG_ALGO_H

#include <cstddef>
#include <vector>

namespace sg {

// AIRealRect 是 Y 轴向上的（top > bottom），这里保持一致，避免来回翻转。
struct Rect {
    double left   = 0.0;
    double bottom = 0.0;
    double right  = 0.0;
    double top    = 0.0;
};

inline double Width(const Rect& r)  { return r.right - r.left; }
inline double Height(const Rect& r) { return r.top - r.bottom; }

inline double Area(const Rect& r)
{
    const double w = Width(r);
    const double h = Height(r);
    return (w > 0.0 && h > 0.0) ? w * h : 0.0;
}

inline void Normalize(Rect& r)
{
    if (r.right < r.left) { const double t = r.left; r.left = r.right; r.right = t; }
    if (r.top < r.bottom) { const double t = r.bottom; r.bottom = r.top; r.top = t; }
}

// 向外扩张 d（d 为负则向内收缩）。与 CDR 版 expand_bounding_boxes 一致。
//
// v1.2.2 修的 bug：d 为负且 |d| 超过一半宽/高时，left 会跑到 right 右边，
// 靠 Normalize 交换端点就变成 |w - 2d| —— 框反而“镜像”变大了：
//   2pt 的小点 + 容差 -2.83pt  →  3.66pt（本该收缩到 0）
//   10pt 的框 + 容差 -6        →  2pt（本该 0）
// 选中一堆小图标再给个负数容差时，这些对象的框会膨胀，把旁边无关的对象并进来。
// 现在收缩量按中心对称夹住：最多收到中心点（宽/高归 0），不会再反向长大。
inline void Expand(Rect& r, double d)
{
    if (d > 0.0) {
        r.left   -= d;
        r.right  += d;
        r.bottom -= d;
        r.top    += d;
        return;
    }
    if (d == 0.0) return;

    const double inv = -d;                                  // 需要收进来的量
    const double cx  = (r.left + r.right) * 0.5;
    const double cy  = (r.bottom + r.top)  * 0.5;

    double halfW = (r.right - r.left) * 0.5;
    double halfH = (r.top - r.bottom) * 0.5;
    halfW = (halfW > inv) ? halfW - inv : 0.0;              // 不足就收到中心点
    halfH = (halfH > inv) ? halfH - inv : 0.0;

    r.left   = cx - halfW;
    r.right  = cx + halfW;
    r.bottom = cy - halfH;
    r.top    = cy + halfH;
}

// AABB 相交判定，开区间（仅边贴边不算相交），与 CDR 版 isOverlapped 一致。
inline bool Overlaps(const Rect& a, const Rect& b)
{
    return a.left < b.right && b.left < a.right &&
           a.bottom < b.top && b.bottom < a.top;
}

//----------------------------------------------------------------------------
// 并查集（路径压缩 + 按秩合并）
//----------------------------------------------------------------------------
class UnionFind {
public:
    explicit UnionFind(std::size_t n)
        : parent_(n), rank_(n, 0)
    {
        for (std::size_t i = 0; i < n; ++i) parent_[i] = static_cast<int>(i);
    }

    int Find(int x)
    {
        while (parent_[x] != x) {
            parent_[x] = parent_[parent_[x]];   // 路径减半
            x = parent_[x];
        }
        return x;
    }

    // 返回 true 表示这次真的发生了合并
    bool Unite(int a, int b)
    {
        int ra = Find(a);
        int rb = Find(b);
        if (ra == rb) return false;
        if (rank_[ra] < rank_[rb]) { const int t = ra; ra = rb; rb = t; }
        parent_[rb] = ra;
        if (rank_[ra] == rank_[rb]) ++rank_[ra];
        return true;
    }

private:
    std::vector<int>          parent_;
    std::vector<unsigned char> rank_;
};

// 统计信息，用于把耗时/比较次数回报给用户（对应 CDR 版的 runtime[] 提示）
struct ClusterStats {
    long long pairTests    = 0;   // 实际做相交测试的对象对数量
    long long unions       = 0;   // 合并次数
    long long clusters     = 0;   // 结果组数
    long long multiClusters= 0;   // 元素数 >= 2 的组数
};

// 全量聚类：每个下标恰好属于一个组，组内下标升序，组间按首元素升序。
// expand 就是容差（单位与 rects 相同，AI 里是 pt）。
std::vector<std::vector<int>> ClusterRects(const std::vector<Rect>& rects,
                                           double expand,
                                           ClusterStats* stats = nullptr);

// 只对 subset 里的下标做聚类（用于“仅同一图层内群组”）。
// 返回值里的下标是 rects 的原始下标。
std::vector<std::vector<int>> ClusterSubset(const std::vector<Rect>& rects,
                                            const std::vector<int>&  subset,
                                            double expand,
                                            ClusterStats* stats = nullptr);

} // namespace sg

#endif // SG_ALGO_H
