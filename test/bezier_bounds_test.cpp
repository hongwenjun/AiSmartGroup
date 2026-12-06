//----------------------------------------------------------------------------
// bezier_bounds_test.cpp -- 验证 BezierBounds.h 的极值计算
//
// 辅助线物件的外框完全靠这段数学算，所以单独测一遍：
//   · 圆（4 段三次贝塞尔逼近）→ 外框必须是 ±r
//   · 正方形（直线段）        → 外框精确
//   · 90° 圆弧               → 与按 10 万点采样得到的包围盒比较
//   · 椭圆                    → 外框必须是 ±a, ±b
//
// 编译（不需要 SDK）：
//   cl /nologo /EHsc /MD /O2 /utf-8 test\bezier_bounds_test.cpp /Fetest\bezier_bounds_test.exe
//----------------------------------------------------------------------------
#include "../src/BezierBounds.h"

#include <cmath>
#include <cstdio>

namespace {

int g_fail = 0;

void Check(const char* name, double got, double want, double eps = 1e-6)
{
    const bool ok = std::fabs(got - want) <= eps;
    if (!ok) ++g_fail;
    std::printf("  %-22s got %12.6f  want %12.6f  %s\n",
                name, got, want, ok ? "OK" : "<-- FAIL");
}

void CheckRect(const char* name, const sg::Rect& r, double l, double b, double rr, double t,
               double eps = 1e-6)
{
    std::printf("%s\n", name);
    Check("left",   r.left,   l,  eps);
    Check("bottom", r.bottom, b,  eps);
    Check("right",  r.right,  rr, eps);
    Check("top",    r.top,    t,  eps);
}

// kappa：用 4 段三次贝塞尔逼近圆的控制点系数
const double kKappa = 0.5522847498307936;

// 半径 r 的圆：4 段，起点 (r,0) 逆时针
sg::Rect CircleRect(double r, double cx, double cy)
{
    sg::Rect acc;
    bool any = false;

    const double k = kKappa * r;
    // (r,0) -> (0,r) -> (-r,0) -> (0,-r) -> (r,0)
    struct Seg { double h0, v0, h1, v1, h2, v2, h3, v3; };
    const Seg segs[4] = {
        { cx + r, cy + 0, cx + r, cy + k, cx + k, cy + r, cx + 0, cy + r },
        { cx + 0, cy + r, cx - k, cy + r, cx - r, cy + k, cx - r, cy + 0 },
        { cx - r, cy + 0, cx - r, cy - k, cx - k, cy - r, cx + 0, cy - r },
        { cx + 0, cy - r, cx + k, cy - r, cx + r, cy - k, cx + r, cy + 0 },
    };
    for (const Seg& s : segs)
        sg::bez::AddSegment(acc, any, s.h0, s.v0, s.h1, s.v1, s.h2, s.v2, s.h3, s.v3);

    sg::Normalize(acc);
    return acc;
}

sg::Rect SquareRect(double x0, double y0, double side)
{
    sg::Rect acc;
    bool any = false;
    const double x1 = x0 + side, y1 = y0 + side;
    // 直线段：控制点 = 端点
    sg::bez::AddSegment(acc, any, x0, y0, x0, y0, x1, y0, x1, y0);
    sg::bez::AddSegment(acc, any, x1, y0, x1, y0, x1, y1, x1, y1);
    sg::bez::AddSegment(acc, any, x1, y1, x1, y1, x0, y1, x0, y1);
    sg::bez::AddSegment(acc, any, x0, y1, x0, y1, x0, y0, x0, y0);
    sg::Normalize(acc);
    return acc;
}

// 90° 圆弧（半径 r，从 (r,0) 到 (0,r)），k 是控制点长度
double ArcSweepMax(double r, int samples, bool checkY, double* outMin)
{
    // 采样求真实包围盒，用来对照
    const double k = kKappa * r;
    double mn = 1e30, mx = -1e30;
    for (int i = 0; i <= samples; ++i) {
        const double t = static_cast<double>(i) / samples;
        const double h = sg::bez::At(r, r, k, 0, t);
        const double v = sg::bez::At(0, k, r, r, t);
        const double val = checkY ? v : h;
        if (val < mn) mn = val;
        if (val > mx) mx = val;
    }
    if (outMin) *outMin = mn;
    return mx;
}

} // namespace

int main()
{
    std::printf("== BezierBounds 自测 ==\n");

    // 1) 圆：外框必须精确等于 ±r（控制点包围盒会略大，这里不能大）
    CheckRect("圆 r=50 @ (10, 20)", CircleRect(50.0, 10.0, 20.0),
              -40.0, -30.0, 60.0, 70.0);

    // 2) 正方形：直线段
    CheckRect("正方形 (0,0) 边 100", SquareRect(0.0, 0.0, 100.0),
              0.0, 0.0, 100.0, 100.0);

    // 3) 90° 圆弧：解方程得到的极值 ≈ 采样极值
    {
        sg::Rect acc;
        bool any = false;
        const double r = 30.0, k = kKappa * r;
        sg::bez::AddSegment(acc, any, r, 0, r, k, k, r, 0, r);
        sg::Normalize(acc);

        double mn = 0.0;
        const double sampledMaxY = ArcSweepMax(r, 200000, true, &mn);

        std::printf("90° 圆弧 r=30\n");
        Check("top vs 采样", acc.top, sampledMaxY, 1e-4);
        Check("right", acc.right, r, 1e-6);
        Check("bottom", acc.bottom, 0.0, 1e-6);
    }

    // 4) 椭圆：外框 = ±a, ±b
    {
        const double a = 80.0, b = 40.0;
        sg::Rect acc;
        bool any = false;
        const double ka = kKappa * a, kb = kKappa * b;
        sg::bez::AddSegment(acc, any,  a, 0,  a, kb, ka,  b,  0,  b);
        sg::bez::AddSegment(acc, any,  0, b, -ka, b, -a, kb, -a,  0);
        sg::bez::AddSegment(acc, any, -a, 0, -a,-kb, -ka,-b,  0, -b);
        sg::bez::AddSegment(acc, any,  0,-b,  ka,-b,  a,-kb,  a,  0);
        sg::Normalize(acc);
        CheckRect("椭圆 a=80 b=40", acc, -a, -b, a, b);
    }

    std::printf(g_fail == 0 ? "\n全部通过\n" : "\n有 %d 项失败\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
