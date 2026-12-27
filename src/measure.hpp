#pragma once

#include "view.hpp"

namespace ql {
enum class Measure { Distance, Angle, Diameter, ToPlane, Circle, Centers };
struct Units {
    std::string label;
    double factor = 1;
    std::string length(double n, int decimals = 3) const;
};
struct Reading {
    std::string text, details;
    std::vector<glm::vec3> line;
    glm::vec3 anchor{};
    bool valid = false;
};
std::string number(double x, int decimals = 3);
size_t pointCount(Measure mode);
Hit pickCircle(const View& view,glm::vec2 cursor);
Reading measure(const std::vector<Hit>& points, Measure mode, const Units& units);
} // namespace ql
