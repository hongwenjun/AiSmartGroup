#include "Algo.h"

#include <algorithm>
#include <map>
#include <numeric>

namespace sg {

namespace {

// 对“已经扩张好”的 box 做扫描线聚类，local 是 box 的局部下标 0..m-1
std::vector<std::vector<int>> ClusterLocal(const std::vector<Rect>& box,
                                           double expand,
                                           ClusterStats* stats)
{
    const int m = static_cast<int>(box.size());
    std::vector<std::vector<int>> result;
    if (m == 0) return result;
    (void)expand;   // 扩张已在调用方完成

    UnionFind uf(static_cast<std::size_t>(m));

    // 按 left 升序排（left 相同则按原下标，保证结果稳定可复现）
    std::vector<int> order(static_cast<std::size_t>(m));
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&box](int a, int b) {
        if (box[a].left != box[b].left) return box[a].left < box[b].left;
        return a < b;
    });

    for (int ii = 0; ii < m; ++ii) {
        const int  i  = order[ii];
        const Rect& a = box[i];
        for (int jj = ii + 1; jj < m; ++jj) {
            const int  j  = order[jj];
            const Rect& b = box[j];
            // 后面所有 box 的 left 都 >= b.left，可以安全地整段跳过
            if (b.left > a.right) break;
            if (stats) ++stats->pairTests;
            // 完整 AABB 判定（x 方向也要严格相交，仅贴边不算）
            if (Overlaps(a, b)) {
                if (uf.Unite(i, j) && stats) ++stats->unions;
            }
        }
    }

    std::map<int, std::vector<int>> buckets;
    for (int k = 0; k < m; ++k) buckets[uf.Find(k)].push_back(k);

    result.reserve(buckets.size());
    for (auto& kv : buckets) {
        std::vector<int>& g = kv.second;
        std::sort(g.begin(), g.end());
        result.push_back(g);
    }
    std::sort(result.begin(), result.end(),
              [](const std::vector<int>& a, const std::vector<int>& b) {
                  return a.front() < b.front();
              });
    return result;
}

} // namespace

std::vector<std::vector<int>> ClusterSubset(const std::vector<Rect>& rects,
                                            const std::vector<int>&  subset,
                                            double expand,
                                            ClusterStats* stats)
{
    const std::size_t m = subset.size();
    std::vector<std::vector<int>> result;
    if (m == 0) return result;

    std::vector<Rect> box(m);
    for (std::size_t k = 0; k < m; ++k) {
        Rect r = rects[static_cast<std::size_t>(subset[k])];
        Normalize(r);
        Expand(r, expand);     // 收缩过度时已在 Expand 内部夹到中心点，不会反向变大
        Normalize(r);          // 再兜一道，保证聚类时 left<=right / bottom<=top
        box[k] = r;
    }

    // 统一做一次“扩张 + 归一化”后再聚类，避免在 ClusterLocal 里重复处理
    std::vector<std::vector<int>> local = ClusterLocal(box, expand, stats);
    if (stats) {
        stats->clusters += static_cast<long long>(local.size());
        for (const auto& g : local)
            if (g.size() >= 2) ++stats->multiClusters;
    }

    result.reserve(local.size());
    for (auto& g : local) {
        std::vector<int> mapped;
        mapped.reserve(g.size());
        for (int idx : g) mapped.push_back(subset[static_cast<std::size_t>(idx)]);
        std::sort(mapped.begin(), mapped.end());
        result.push_back(std::move(mapped));
    }
    std::sort(result.begin(), result.end(),
              [](const std::vector<int>& a, const std::vector<int>& b) {
                  return a.front() < b.front();
              });
    return result;
}

std::vector<std::vector<int>> ClusterRects(const std::vector<Rect>& rects,
                                           double expand,
                                           ClusterStats* stats)
{
    std::vector<int> all(rects.size());
    std::iota(all.begin(), all.end(), 0);
    return ClusterSubset(rects, all, expand, stats);
}

} // namespace sg
