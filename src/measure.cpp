#include "measure.hpp"
#include "closest.hpp"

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

std::string Units::area(double n) const {
    return number(n*factor*factor) + (label.empty() ? " 平方单位" : " " + label + "²");
}

namespace {
std::string components(dvec3 a,dvec3 b,const Units& units) {
    auto d=abs(b-a);
    // Do not suppress real offsets just because the origin is far away.
    double noise=std::min(1e-8,length(d)*1e-12);
    for (int i=0;i<3;++i) if (d[i]<noise) d[i]=0;
    return "ΔX "+units.length(d.x)+"    ΔY "+units.length(d.y)+"    ΔZ "+units.length(d.z);
}

std::string diameterRadius(double radius,const Units& units,bool cad) {
    return std::string(cad?"":"≈ ")+"Ø "+units.length(2*radius)+"    R "+units.length(radius);
}

Reading featureReading(const std::vector<Hit>& hits,Measure mode,const Units& units) {
    Reading r;
    if (hits.empty()) {
        r.text=mode==Measure::Face?"选择一个面":"选择一条边";
        r.hint=mode==Measure::Face?"单选看面积，再选一个面看间距":
            mode==Measure::Edge?"单选看边长，再选一条边看间距":"先选边，再选面查看最短间距";
        return r;
    }
    if (!hits[0].feature || hits.size()>2 || (hits.size()==2 && !hits[1].feature)) return r;
    const auto& a=*hits[0].feature;
    auto scalar=[&](const Feature& f) {
        return std::string(f.fromCad?"":"≈ ")+(f.stride==3?units.area(f.value):units.length(f.value));
    };
    if (hits.size()==1) {
        r.anchor=hits[0].point;
        r.text=(a.stride==3?"面积 ":"边长 ")+scalar(a);
        r.details=a.fromCad?"CAD 源几何":"预览网格";
        if (hits[0].radius>0) r.details=diameterRadius(hits[0].radius,units,hits[0].cadCircle)+"   ·   "+r.details;
        r.hint=r.details+"   ·   "+(mode==Measure::Edge?"再选一条边查看间距":"再选一个面查看间距");
        r.valid=true;
        return r;
    }
    const auto& b=*hits[1].feature;
    if (sameFeature(hits[0],hits[1])) {r.text="请选择不同的对象";return r;}
    const auto pair=closestPair(a.vertices,b.vertices,a.stride,b.stride);
    r.anchor=vec3((pair.a+pair.b)*.5);
    r.line={vec3(pair.a),vec3(pair.b)};
    auto gap=distance(pair.a,pair.b);
    if (gap<std::min(1e-8,std::max(length(pair.a),length(pair.b))*1e-13)) gap=0;
    r.text="最短间距 ≈ "+units.length(gap);
    if (length(a.axis)>.9 && length(b.axis)>.9) {
        double angle=degrees(std::atan2(length(cross(a.axis,b.axis)),std::abs(dot(a.axis,b.axis))));
        if (a.stride!=b.stride) angle=90-angle;
        if (angle<.0001) {
            r.details="平行";
            auto offset=pair.b-pair.a;
            if (a.stride==3 && b.stride==3 && std::abs(dot(offset,a.axis))<1e-8) r.details="共面";
            if (a.stride==2 && b.stride==2 && length(cross(offset,a.axis))<1e-8) r.details="共线";
        } else r.details=std::abs(angle-90)<.0001?"垂直 · 90°":"夹角 "+number(angle,2)+"°";
        r.details+="    ";
    }
    r.details+=components(pair.a,gap==0?pair.a:pair.b,units);
    r.sizes="    ① "+scalar(a)+"    ② "+scalar(b);
    r.valid=true;
    return r;
}
} // namespace

size_t pointCount(Measure mode) {
    if (mode==Measure::Circle) return 1;
    return mode==Measure::Angle || mode==Measure::Diameter ? 3 : 2;
}

Reading measure(const std::vector<Hit>& points, Measure mode, const Units& units) {
    if (featureMode(mode)) return featureReading(points,mode,units);
    Reading r;
    for (auto& p : points) r.line.push_back(p.point);
    if (points.size() != pointCount(mode)) {
        if (mode == Measure::Circle || mode == Measure::Centers) {
            r.text = mode==Measure::Circle ? "测量直径和半径" : points.empty() ? "选取圆边" : "选取第二条圆边";
            r.details = mode==Measure::Circle ? "点圆边、圆弧、孔壁或圆柱面" : "依次点击两条圆形轮廓线";
        } else if (mode == Measure::ToPlane) r.text = points.empty() ? "选取起点" : "选取目标平面";
        else if (mode == Measure::Angle && points.size()==1) r.text = "选取角的顶点";
        else r.text = "选取第 " + std::to_string(points.size()+1) + " 个点";
        return r;
    }
    if (mode==Measure::Circle) {
        const auto& circle=points.front();
        if (!(circle.radius>0)) {r.text="未识别出圆边";return r;}
        r.anchor=circle.point;
        r.text=diameterRadius(circle.radius,units,circle.cadCircle);
        r.details=circle.cadCircle?"CAD 源几何":"预览网格拟合";
        r.valid=true;return r;
    }
    dvec3 p = points[0].point, q = points[1].point;
    r.anchor = vec3((p + q) * .5);
    if (mode == Measure::Distance) {
        r.text=components(p,q,units);
        r.hint="模型坐标系   ·   各轴绝对间距";
    } else if (mode == Measure::Centers) {
        r.text = units.length(distance(p,q));
        r.details="圆心距    "+components(p,q,units);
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
            r.text = diameterRadius(radius,units,false);
            r.details = "三点定圆";
        }
    }
    r.valid = true;
    return r;
}
} // namespace ql
