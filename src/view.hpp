#pragma once

#include "io.hpp"
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <memory>

namespace ql {
enum class Style { Edges, Solid, Wire, Xray };
enum class Direction { Iso, Front, Right, Top, Back, Left, Bottom };
struct Feature {
    int stride = 0;  // pairs of edge endpoints, or triples of face vertices
    uint32_t first = 0;
    std::vector<glm::dvec3> vertices; // assembly coordinates, including instance placement
    double value = 0;
    bool fromCad = false;
    glm::dvec3 axis{}; // direction of a straight edge or normal of a plane, zero for curves
};
struct Hit {
    int part = -1;
    glm::vec3 point{};
    bool snapped = false;
    glm::vec3 normal{};
    double radius = 0;
    uint32_t triangle = UINT32_MAX; // index buffer offset, absent on section caps and lines
    std::shared_ptr<const Feature> feature{};
    bool cadCircle = false;
};

struct Orbit {
    glm::vec3 pivot{}, target{};
    glm::quat camera{1,0,0,0};
};

struct View {
    const Document* doc = nullptr;
    std::vector<bool> hidden;
    int selected = -1;
    int width = 1, height = 1;
    glm::quat camera{1,0,0,0};
    glm::vec3 target{};
    float extent = 1;
    glm::vec2 fittedSize{};
    float exploded = 0;
    int section = -1;
    float slice = 0.5f;
    bool reverse = false;
    bool fill = true;
    Style style = Style::Edges;
    bool dark = false;
    bool grid = true;
    bool measure = false;
    std::vector<Hit> points;
    Hit hover;

    void reset(const Document* document);
    void orient(Direction where);
    void fit(int only = -1);
    Orbit beginOrbit(glm::vec2 cursor) const;
    void orbit(const Orbit& start, glm::vec2 drag);
    void pan(float dx, float dy);
    void zoom(float factor, glm::vec2 cursor);
    void resize(int w, int h);
    float navigationScale() const;
    bool hasSelection() const { return selected >= 0 && size_t(selected) < hidden.size(); }
    float pixel() const { return extent / float(height); }
    glm::vec3 offset(size_t i) const;
    glm::mat4 transform(size_t i) const;
    glm::mat4 matrix() const;
    glm::vec2 project(glm::vec3 p) const;
    glm::vec3 unproject(glm::vec2 p) const;
    glm::vec4 plane() const;
    bool crosses(size_t i) const;
    Box visibleBounds(int only = -1) const;
    Hit pick(glm::vec2 cursor, bool snap, bool surfacesOnly=false) const;
    void setVisible(int part, bool show);
    void showAll();
    void isolate();
};
} // namespace ql
