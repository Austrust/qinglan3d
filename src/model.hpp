#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace ql {

// The import process and the viewer share these POD vertex layouts.
struct Vertex {
    glm::vec3 position{};
    glm::vec3 normal{};
    glm::u8vec4 color{0};  // sRGB, alpha 0 means inherit the instance color
};
static_assert(sizeof(Vertex) == 28 && sizeof(glm::vec3) == 12);

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> triangles; // indices, 3 per triangle
    std::vector<glm::vec3> edges;   // feature lines, 2 points per segment
};

inline constexpr glm::vec3 steel{0.64f, 0.73f, 0.81f};

struct Part {
    std::string name;
    std::string group; // optional assembly ancestry, separated by " / "
    uint32_t mesh = 0;
    glm::mat4 transform{1.0f}; // mesh local to world
    glm::vec3 color = steel;  // sRGB 0..1
};

struct Scene {
    std::string format;   // e.g. STEP, STL
    std::string unit;     // "mm" if known and normalized, empty if unitless
    std::string note;     // optional short warning shown after import
    std::vector<Mesh> meshes;
    std::vector<Part> parts;
};

// Lowercase extension, no leading dot. Throw std::runtime_error on failure.
Scene importCad(const std::string& path, const std::string& ext, bool fine);
Scene importMesh(const std::string& path, const std::string& ext);
Scene importSolidWorks(const std::string& path, const std::string& ext);

} // namespace ql
