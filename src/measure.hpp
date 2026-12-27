#pragma once

#include "view.hpp"

namespace ql {
enum class Measure { Distance, Edge, Face, Circle, EdgeFace, Angle, Diameter, ToPlane, Centers };
inline bool featureMode(Measure m) { return m==Measure::Edge || m==Measure::Face || m==Measure::EdgeFace; }
struct Units {
    std::string label;
    double factor = 1;
    std::string length(double n, int decimals = 3) const;
    std::string area(double n) const;
};
struct Reading {
    std::string text, details, hint, sizes;
    std::vector<glm::vec3> line;
    glm::vec3 anchor{};
    bool valid = false;
};
std::string number(double x, int decimals = 3);
size_t pointCount(Measure mode);
struct EdgePick {
    int part = -1;
    uint32_t first = 0;
    glm::vec3 point{};
};
EdgePick nearestEdge(const View& view,glm::vec2 cursor);
Hit meshCircleEdge(const View& view,int part,uint32_t seed,Feature& feature);
Hit roundAt(const View& view,int part,uint32_t seed,glm::vec3 point,bool face);
Hit pickFeature(const View& view,glm::vec2 cursor,bool face);
bool sameFeature(const Hit& a,const Hit& b);
Hit pickCircle(const View& view,glm::vec2 cursor,bool allowFace=true);
Reading measure(const std::vector<Hit>& points, Measure mode, const Units& units);
} // namespace ql
