#pragma once

#include <glm/glm.hpp>
#include <vector>

namespace ql {
struct ClosestPair {
    glm::dvec3 a{}, b{};
};

// Each nonempty array contains independent endpoint pairs (stride 2) or
// triangle triples (stride 3). The returned points follow the input order.
ClosestPair closestPair(const std::vector<glm::dvec3>& a, const std::vector<glm::dvec3>& b, int stride);
ClosestPair closestPair(const std::vector<glm::dvec3>& a, const std::vector<glm::dvec3>& b,
                        int strideA, int strideB);
} // namespace ql
