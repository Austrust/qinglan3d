#include "measure.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>

namespace ql {
using namespace glm;
std::string number(double x, int precision) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    if (std::abs(x) > 1.e8 || (x != 0 && std::abs(x) < std::pow(10.,-precision))) {
        s << std::setprecision(3) << x;
        return s.str();
    }
    s << std::fixed << std::setprecision(precision) << (x == 0 ? 0 : x);
    auto v = s.str();
    if (v.find('.') != std::string::npos) {
        while (v.back() == '0') v.pop_back();
        if (v.back() == '.') v.pop_back();
    }
    return v;
}

std::string Units::length(double n, int precision) const {
    return number(n*factor,precision) + (label.empty() ? "" : " " + label);
}

size_t pointCount(Measure mode) {
    if (mode==Measure::Circle) return 1;
    return mode==Measure::Angle || mode==Measure::Diameter ? 3 : 2;
}

Reading measure(const std::vector<Hit>& points, Measure mode, const Units& units) {
    Reading r;
    for (auto& p : points) r.line.push_back(p.point);
    if (points.size() != pointCount(mode)) {
        if (mode == Measure::Circle || mode == Measure::Centers) {
            r.text = points.empty() ? "选取圆边" : "选取第二条圆边";
            r.details = "点击完整圆孔或圆柱的轮廓线";
        } else if (mode == Measure::ToPlane) r.text = points.empty() ? "选取起点" : "选取目标平面";
        else if (mode == Measure::Angle && points.size()==1) r.text = "选取角的顶点";
        else r.text = "选取第 " + std::to_string(points.size()+1) + " 个点";
        return r;
    }
    if (mode==Measure::Circle) {
        const auto& circle=points.front();
        if (!(circle.radius>0)) {r.text="未识别出圆边";return r;}
        r.anchor=circle.point;
        r.text="Ø "+units.length(circle.radius*2);
        r.details="R "+units.length(circle.radius)+"   ·   圆边拟合值";
        r.valid=true;return r;
    }
    dvec3 p = points[0].point, q = points[1].point;
    r.anchor = vec3((p + q) * .5);
    if (mode == Measure::Distance || mode == Measure::Centers) {
        auto d = abs(p - q) * units.factor;
        r.text = units.length(distance(p,q));
        r.details = "ΔX " + number(d.x) + "   ΔY " + number(d.y) + "   ΔZ " + number(d.z);
        if (mode==Measure::Centers) r.details="圆心距    "+r.details;
    } else if (mode == Measure::ToPlane) {
        dvec3 n = points[1].normal;
        if (length(n) < .1) { r.text = "请选择一个面"; return r; }
        n = normalize(n);
        double h = dot(q-p,n);
        r.line[1] = vec3(p + n * h);
        r.anchor = vec3(p + .5*n*h);
        r.text = units.length(std::abs(h));
        r.details = "到所选三角面延展平面的垂距";
    } else {
        dvec3 h = points[2].point;
        dvec3 a = p - q, b = h - q, c = cross(a,b);
        double la = length(a), lb = length(b), lc = length(c);
        if (!la || !lb) { r.text = "测量点重合，请重新选点"; return r; }
        if (mode == Measure::Angle) {
            r.text = number(degrees(std::atan2(lc,dot(a,b))),2) + "°";
            r.details = "以第 2 点为顶点";
            r.anchor = vec3(q);
        } else {
            if (lc < 1.e-6 * la * lb) { r.text = "三点接近共线，请重新选点"; return r; }
            auto center = q + (dot(a,a)*cross(b,c)+dot(b,b)*cross(c,a))/(2.0*lc*lc);
            double radius = distance(center,p);
            auto u = p-center, v = cross(c/lc,u);
            r.line.clear();
            for (int i=0; i<=120; ++i) {
                double t = two_pi<double>() * (i/120.0);
                r.line.push_back(vec3(center+u*std::cos(t)+v*std::sin(t)));
            }
            r.anchor = vec3(center);
            r.text = "Ø " + units.length(2*radius);
            r.details = "R " + units.length(radius);
        }
    }
    r.valid = true;
    return r;
}
} // namespace ql
