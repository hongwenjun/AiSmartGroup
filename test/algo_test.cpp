//----------------------------------------------------------------------------
// algo_test.cpp -- 算法自测（不需要 Illustrator SDK，用普通 C++ 编译器直接跑）
//
//   g++ -std=c++17 -O2 Algo.cpp algo_test.cpp -o algo_test
//   ./algo_test
//
// 验证点：
//   1) 扫描线版聚类与暴力 O(n^2) 版结果完全一致
//   2) 分组是一个严格的划分（每个下标出现且只出现一次）
//   3) 容差正/负、链式重叠、网格阵列等场景符合预期
//   4) 规模测试：2 万对象下的耗时
//----------------------------------------------------------------------------
#include "../src/Algo.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>

namespace {

bool SamePartition(std::vector<std::vector<int>> a, std::vector<std::vector<int>> b)
{
    auto norm = [](std::vector<std::vector<int>>& v) {
        for (auto& g : v) std::sort(g.begin(), g.end());
        std::sort(v.begin(), v.end());
    };
    norm(a);
    norm(b);
    return a == b;
}

// 暴力参考实现：完全不优化，直接两两比较
std::vector<std::vector<int>> BruteForce(const std::vector<sg::Rect>& rects, double expand)
{
    const int n = static_cast<int>(rects.size());
    std::vector<sg::Rect> box(rects);
    for (auto& r : box) {
        sg::Normalize(r);
        sg::Expand(r, expand);
        sg::Normalize(r);
    }
    sg::UnionFind uf(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (sg::Overlaps(box[i], box[j])) uf.Unite(i, j);

    std::vector<std::vector<int>> out;
    std::map<int, std::vector<int>> buckets;
    for (int i = 0; i < n; ++i) buckets[uf.Find(i)].push_back(i);
    for (auto& kv : buckets) out.push_back(kv.second);
    return out;
}

bool CheckPartition(const std::vector<std::vector<int>>& groups, int n)
{
    std::vector<int> seen(static_cast<std::size_t>(n), 0);
    for (const auto& g : groups)
        for (int i : g) {
            if (i < 0 || i >= n) return false;
            if (seen[static_cast<std::size_t>(i)]++ != 0) return false;
        }
    for (int i = 0; i < n; ++i)
        if (seen[static_cast<std::size_t>(i)] != 1) return false;
    return true;
}

int g_failures = 0;
void Expect(bool cond, const char* what)
{
    if (!cond) {
        std::printf("  [FAIL] %s\n", what);
        ++g_failures;
    }
}

} // namespace

int main()
{
    std::printf("== 1. 随机矩形 vs 暴力实现 ==\n");
    {
        std::mt19937 rng(20261204);
        std::uniform_real_distribution<double> pos(0.0, 500.0);
        std::uniform_real_distribution<double> siz(1.0, 80.0);
        const double tolerances[] = { 0.0, 2.0, 10.0, -1.0, -5.0 };

        for (int round = 0; round < 60; ++round) {
            const int n = 5 + (round * 7) % 120;
            std::vector<sg::Rect> rects(static_cast<std::size_t>(n));
            for (auto& r : rects) {
                r.left   = pos(rng);
                r.bottom = pos(rng);
                r.right  = r.left + siz(rng);
                r.top    = r.bottom + siz(rng);
            }
            for (double tol : tolerances) {
                std::vector<std::vector<int>> fast = sg::ClusterRects(rects, tol);
                std::vector<std::vector<int>> slow = BruteForce(rects, tol);
                if (!SamePartition(fast, slow)) {
                    std::printf("  [FAIL] round=%d n=%d tol=%.1f 结果不一致\n", round, n, tol);
                    ++g_failures;
                }
                if (!CheckPartition(fast, n)) {
                    std::printf("  [FAIL] round=%d n=%d tol=%.1f 不是合法划分\n", round, n, tol);
                    ++g_failures;
                }
            }
        }
        std::printf("  完成 60 轮 x 5 种容差\n");
    }

    std::printf("== 2. 链式重叠应合并成 1 组 ==\n");
    {
        // A-B 重叠，B-C 重叠，A-C 不重叠
        std::vector<sg::Rect> rects = {
            {  0, 0, 100, 100 },
            { 90, 0, 190, 100 },
            {180, 0, 280, 100 },
            {500, 500, 600, 600 },
        };
        auto g = sg::ClusterRects(rects, 0.0);
        Expect(g.size() == 2, "链式重叠合并");
        Expect(g[0].size() == 3, "链式组含 3 个元素");
        Expect(g[1].size() == 1, "孤立对象单独成组");
    }

    std::printf("== 3. 容差把“刚好不重叠”的两个框并到一起 ==\n");
    {
        std::vector<sg::Rect> rects = {
            {  0, 0, 100, 100 },
            {104, 0, 204, 100 },   // 间隙 4
        };
        auto g0 = sg::ClusterRects(rects, 0.0);
        auto g1 = sg::ClusterRects(rects, 2.0);   // 两边各扩 2 -> 刚好贴边
        auto g2 = sg::ClusterRects(rects, 2.5);
        Expect(g0.size() == 2, "容差 0 时不合并");
        Expect(g1.size() == 2, "容差 2 时刚好贴边，按 AABB 语义不算相交");
        Expect(g2.size() == 1, "容差 2.5 时合并为 1 组");
    }

    std::printf("== 4. 负容差应把轻微重叠拆开 ==\n");
    {
        std::vector<sg::Rect> rects = {
            {  0, 0, 100, 100 },
            { 98, 0, 198, 100 },   // 重叠 2
        };
        auto g0 = sg::ClusterRects(rects,  0.0);
        auto g1 = sg::ClusterRects(rects, -1.0);
        auto g2 = sg::ClusterRects(rects, -2.0);
        Expect(g0.size() == 1, "容差 0 时重叠 -> 1 组");
        Expect(g1.size() == 2, "容差 -1 时收缩到贴边 -> 2 组");
        Expect(g2.size() == 2, "容差 -2 时完全分离 -> 2 组");
    }

    std::printf("== 5. 网格阵列 ==\n");
    {
        std::vector<sg::Rect> rects;
        const double gap = 10.0;
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 3; ++col) {
                sg::Rect r;
                r.left   = col * (50 + gap);
                r.bottom = row * (50 + gap);
                r.right  = r.left + 50;
                r.top    = r.bottom + 50;
                rects.push_back(r);
            }
        auto g0 = sg::ClusterRects(rects, 0.0);
        auto g4 = sg::ClusterRects(rects, 4.0);   // 10 - 2*4 = 2 > 0，仍不相交
        auto g6 = sg::ClusterRects(rects, 6.0);   // 10 - 2*6 = -2，全部串成一片
        Expect(g0.size() == 12, "无容差：12 个独立小组");
        Expect(g4.size() == 12, "容差 4：仍然彼此分离");
        Expect(g6.size() == 1, "容差 6：行列方向都重叠，合并成 1 组");
        // 用暴力实现交叉验证，避免主观预期写错
        Expect(SamePartition(g6, BruteForce(rects, 6.0)), "网格场景与暴力实现一致");
    }

    std::printf("== 6. 负容差收缩过度不应反向变大 ==\n");
    {
        // 以前的实现：2pt 的小点 + 容差 -10 → left>right，Normalize 交换端点后
        // 得到 18pt 的框，比原来大 9 倍，旁边的对象就被误并进来了。
        sg::Rect dot{ 0, 0, 2, 2 };
        sg::Normalize(dot);
        sg::Expand(dot, -10.0);
        sg::Normalize(dot);
        Expect(std::fabs(sg::Width(dot))  < 1e-9, "2pt 小点收缩过度后宽度应为 0");
        Expect(std::fabs(sg::Height(dot)) < 1e-9, "2pt 小点收缩过度后高度应为 0");

        // 10pt 框 + -6：正确是 0，以前会得到 2
        sg::Rect ten{ 0, 0, 10, 10 };
        sg::Expand(ten, -6.0);
        sg::Normalize(ten);
        Expect(std::fabs(sg::Width(ten))  < 1e-9, "10pt 框 tol=-6 宽度应为 0");
        Expect(std::fabs(sg::Height(ten)) < 1e-9, "10pt 框 tol=-6 高度应为 0");

        // 没越界时行为和以前一致：10pt 框 -4 应剩 2pt，且以中心对称
        sg::Rect quarter{ 0, 0, 10, 10 };
        sg::Expand(quarter, -4.0);
        sg::Normalize(quarter);
        Expect(std::fabs(sg::Width(quarter) - 2.0) < 1e-9, "10pt 框 tol=-4 应剩 2pt");
        Expect(std::fabs(quarter.left - 4.0) < 1e-9 && std::fabs(quarter.right - 6.0) < 1e-9,
               "收缩应保持中心不动");

        // 端到端：两个相距 3pt 的 2pt 小点，容差 -10 不该因为“膨胀”被并成一组
        std::vector<sg::Rect> rects = {
            { 0, 0, 2, 2 },
            { 5, 0, 7, 2 },
        };
        auto g = sg::ClusterRects(rects, -10.0);
        Expect(g.size() == 2, "收缩过度的小对象不应反向膨胀后被合并");
    }

    std::printf("== 7. 规模测试 ==\n");
    {
        std::mt19937 rng(7);
        std::uniform_real_distribution<double> pos(0.0, 20000.0);
        const int n = 20000;
        std::vector<sg::Rect> rects(static_cast<std::size_t>(n));
        for (auto& r : rects) {
            r.left   = pos(rng);
            r.bottom = pos(rng);
            r.right  = r.left + 40.0;
            r.top    = r.bottom + 40.0;
        }
        sg::ClusterStats st;
        auto t0 = std::chrono::high_resolution_clock::now();
        auto g  = sg::ClusterRects(rects, 2.0, &st);
        auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::printf("  n=%d 组数=%d 相交测试=%lld 耗时=%.1f ms\n",
                    n, static_cast<int>(g.size()), st.pairTests, ms);
        Expect(CheckPartition(g, n), "大规模结果仍是合法划分");
        Expect(ms < 3000.0, "2 万对象应在 3 秒内完成");
    }

    std::printf("\n%s（失败项：%d）\n", g_failures == 0 ? "全部通过" : "存在失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
