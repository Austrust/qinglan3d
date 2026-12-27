#pragma once

#include "model.hpp"

namespace ql {
// Input is one selected instance, before any temporary explode offset.
// All returned pieces are in world coordinates with an identity transform.
// Throw std::runtime_error with a user-friendly reason on failure.
// For a plane cut, result[0] is the half satisfying dot(plane, vec4(p, 1)) >= 0.
std::vector<Mesh> splitPlane(const Mesh& mesh, glm::mat4 transform, glm::vec4 plane);
std::vector<Mesh> splitShells(const Mesh& mesh, glm::mat4 transform);
void writeStl(const std::string& path, const Mesh& mesh, glm::mat4 transform);
} // namespace ql
