//----------------------------------------------------------------------------
// BezierBounds.h -- 三次贝塞尔的精确外框（纯数学，不依赖 SDK）
//
// 为什么要单独放一个头文件：
//   辅助线物件的外框现在完全靠自己按路径段算（SDK 对辅助线的框不可靠），
//   这里一旦算错，表现就是"辅助线尺寸还是不对"，而且很难在 Illustrator 里看出来。
//   把数学部分独立出来，就可以用 test/bezier_bounds_test.cpp 直接对着
//   圆 / 椭圆 / 圆弧做数值验证，不用开 AI。
//
// 做法：B(t) 的极值只可能出现在端点或 B'(t)=0 处，
// 对每一维解二次方程 a·t² + b·t + c = 0（a=-p0+3c1-3c2+p3, b=2(p0-2c1+c2), c=-p0+c1），
// 取 (0,1) 内的根代入 B(t)，再加上两个端点，就是这一段的精确外框。
// ----------------------------------------------------------------------------
#ifndef SG_BEZIER_BOUNDS_H
#define SG_BEZIER_BOUNDS_H

#include "Algo.h"

#include <cmath>

namespace sg {
namespace bez {

// 解 B'(t)/3 = 0，返回 (0,1) 内的根（最多 2 个）
inline void ExtremaT(double p0, double c1, double c2, double p3, double ts[2], int& n)
{
    n = 0;
    const double a = -p0 + 3.0 * c1 - 3.0 * c2 + p3;
    const double b = 2.0 * (p0 - 2.0 * c1 + c2);
    const double c = -p0 + c1;
    const double eps = 1e-12;

    if (std::fabs(a) < eps) {                       // 退化成一次
        if (std::fabs(b) > eps) {
            const double t = -c / b;
            if (t > 0.0 && t < 1.0) ts[n++] = t;
        }
        return;
    }

    const double disc = b * b - 4.0 * a * c;
    if (disc < 0.0) return;

    const double sq = std::sqrt(disc);
    const double t1 = (-b - sq) / (2.0 * a);
    const double t2 = (-b + sq) / (2.0 * a);
    if (t1 > 0.0 && t1 < 1.0) ts[n++] = t1;
    if (t2 > 0.0 && t2 < 1.0) ts[n++] = t2;
}

inline double At(double p0, double c1, double c2, double p3, double t)
{
    const double u = 1.0 - t;
    return u * u * u * p0 + 3.0 * u * u * t * c1 + 3.0 * u * t * t * c2 + t * t * t * p3;
}

inline void UnionPoint(Rect& acc, bool& any, double x, double y)
{
    if (!any) {
        acc.left = acc.right = x;
        acc.bottom = acc.top = y;
        any = true;
        return;
    }
    if (x < acc.left)   acc.left   = x;
    if (x > acc.right)  acc.right  = x;
    if (y < acc.bottom) acc.bottom = y;
    if (y > acc.top)    acc.top    = y;
}

// 把一段三次贝塞尔并入 acc（acc 用 any 标记是否已经有值）
inline void AddSegment(Rect& acc, bool& any,
                       double h0, double v0, double h1, double v1,
                       double h2, double v2, double h3, double v3)
{
    UnionPoint(acc, any, h0, v0);
    UnionPoint(acc, any, h3, v3);

    // 直线段（控制点与端点重合）已由端点覆盖
    if (std::fabs(h1 - h0) < 1e-9 && std::fabs(v1 - v0) < 1e-9 &&
        std::fabs(h2 - h3) < 1e-9 && std::fabs(v2 - v3) < 1e-9)
        return;

    double ts[2];
    int n = 0;

    ExtremaT(h0, h1, h2, h3, ts, n);
    for (int i = 0; i < n; ++i)
        UnionPoint(acc, any, At(h0, h1, h2, h3, ts[i]), At(v0, v1, v2, v3, ts[i]));

    ExtremaT(v0, v1, v2, v3, ts, n);
    for (int i = 0; i < n; ++i)
        UnionPoint(acc, any, At(h0, h1, h2, h3, ts[i]), At(v0, v1, v2, v3, ts[i]));
}

} // namespace bez
} // namespace sg

#endif // SG_BEZIER_BOUNDS_H
