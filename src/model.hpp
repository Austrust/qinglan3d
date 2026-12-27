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

struct FeatureRange {
    uint32_t first, count; // offsets and sizes in individual indices or edge points
    double value;          // local source area or length, 0 to derive from the mesh
};
static_assert(sizeof(FeatureRange) == 16);

struct RoundGeometry {
    uint32_t first; // first edge point or triangle index in a FeatureRange
    uint32_t cylinder; // a cylinder's center can slide along its axis
    glm::vec3 center, axis;
    double radius;
};
static_assert(sizeof(RoundGeometry)==40);

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> triangles; // indices, 3 per triangle
    std::vector<glm::vec3> edges;   // feature lines, 2 points per segment
    // Optional sorted, disjoint ranges in triangles and edges respectively.
    std::vector<FeatureRange> faces, curves;
    std::vector<RoundGeometry> roundFaces, roundEdges;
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
