#pragma once

#include "model.hpp"
#include <limits>

namespace ql {
inline constexpr char cacheVersion[] = "QL3D-03";
struct Box {
    glm::vec3 low{std::numeric_limits<float>::max()};
    glm::vec3 high{std::numeric_limits<float>::lowest()};

    bool valid() const { return low.x <= high.x && low.y <= high.y && low.z <= high.z; }
    void add(glm::vec3 p) { low = glm::min(p, low); high = glm::max(p, high); }
    void add(const Box& b) { if (b.valid()) { add(b.low); add(b.high); } }
    glm::vec3 center() const { return (low + high) * 0.5f; }
    glm::vec3 size() const { return high - low; }
    float span() const { return glm::length(size()); }
    Box shifted(glm::vec3 offset) const { return {low + offset, high + offset}; }
};

struct Document {
    Scene scene;
    Box bounds;
    std::vector<Box> boxes;
    std::string path;
    uint64_t bytes = 0;
    uint64_t triangleCount = 0;
    uint64_t lineCount = 0;
    bool cached = false;
    double seconds = 0;
};

void saveScene(const std::string& target, const Scene& scene);
Document readScene(const std::string& source);
} // namespace ql
