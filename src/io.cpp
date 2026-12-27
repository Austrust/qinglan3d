#include "io.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <type_traits>

namespace ql {
namespace {
constexpr size_t maxBytes = 1536ull * 1024 * 1024;
constexpr uint32_t maxItems = 250000;
constexpr uint32_t maxString = 1u << 20;
constexpr char errorMark[] = "QL3DERR";
[[noreturn]] void invalid() { throw std::runtime_error("预览数据不完整或已损坏，请重新打开文件。"); }

struct Writer {
    std::ofstream stream;
    size_t count = 0;
    explicit Writer(const std::string& path) : stream(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc) {}
    void bytes(const void* data, size_t n) {
        if (n > maxBytes - count) throw std::runtime_error("预览数据超过 1.5 GiB。请简化模型或拆分装配后再试。");
        if (n && !stream.write(static_cast<const char*>(data), n))
            throw std::runtime_error("写入预览失败，请检查缓存目录的可用空间。");
        count += n;
    }
    template<class T> void pod(const T& p) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes(&p, sizeof p);
    }
    template<class T> void array(const T& v) {
        using Item = typename T::value_type;
        static_assert(std::is_trivially_copyable_v<Item>);
        if (v.size() > maxBytes / sizeof(Item)) invalid();
        pod(uint32_t(v.size()));
        bytes(v.data(), v.size() * sizeof(Item));
    }
};

struct Reader {
    std::ifstream stream;
    size_t remaining;
    explicit Reader(const std::string& path) : stream(std::filesystem::u8path(path), std::ios::binary | std::ios::ate) {
        auto n = stream.tellg();
        if (n < 0 || size_t(n) > maxBytes) invalid();
        remaining = size_t(n);
        stream.seekg(0);
    }
    void bytes(void* data, size_t n) {
        if (n > remaining || (n && !stream.read(static_cast<char*>(data), n))) invalid();
        remaining -= n;
    }
    template<class T> void pod(T& p) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes(&p, sizeof p);
    }
    template<class T> void array(T& v, size_t limit = maxBytes) {
        using Item = typename T::value_type;
        static_assert(std::is_trivially_copyable_v<Item>);
        uint32_t n;
        pod(n);
        if (n > limit || n > remaining / sizeof(Item) || (sizeof(Item) == 1 && n > maxString)) invalid();
        v.resize(n);
        bytes(v.data(), n * sizeof(Item));
    }
};

bool finite(glm::vec3 p) {
    return glm::all(glm::lessThan(glm::abs(p), glm::vec3(1e16f)));
}

void validateRanges(const std::vector<FeatureRange>& ranges, size_t size, unsigned stride) {
    uint64_t end = 0;
    for (const auto& r : ranges) {
        if (r.first < end || r.first % stride || !r.count || r.count % stride ||
            !std::isfinite(r.value) || r.value < 0) invalid();
        end = uint64_t(r.first) + r.count;
        if (end > size) invalid();
    }
}

void validateRounds(const std::vector<RoundGeometry>& rounds,const std::vector<FeatureRange>& ranges,bool face) {
    auto it=ranges.begin();
    for (const auto& r:rounds) {
        while (it!=ranges.end() && it->first<r.first) ++it;
        if (it==ranges.end() || it->first!=r.first || r.cylinder>unsigned(face) || !finite(r.center) ||
            !finite(r.axis) || std::abs(glm::length(r.axis)-1)>1e-5 || !(r.radius>0 && r.radius<1e16)) invalid();
        ++it;
    }
}

void validateFeatures(const Mesh& mesh) {
    validateRanges(mesh.faces, mesh.triangles.size(), 3);
    validateRanges(mesh.curves, mesh.edges.size(), 2);
    validateRounds(mesh.roundFaces,mesh.faces,true);
    validateRounds(mesh.roundEdges,mesh.curves,false);
}
} // namespace

void saveScene(const std::string& target, const Scene& scene) {
    if (scene.meshes.empty() || scene.parts.empty()) throw std::runtime_error("文件内没有可显示的面或线段。");
    if (scene.meshes.size() > maxItems || scene.parts.size() > maxItems)
        throw std::runtime_error("装配实例数量过多，请分组导出后再试。");
    for (const auto& mesh : scene.meshes) validateFeatures(mesh);
    Writer out(target);
    out.bytes(cacheVersion, sizeof cacheVersion);
    out.array(scene.format);
    out.array(scene.unit);
    out.array(scene.note);
    out.pod(uint32_t(scene.meshes.size()));
    out.pod(uint32_t(scene.parts.size()));
    for (const auto& mesh : scene.meshes) {
        out.array(mesh.vertices);
        out.array(mesh.triangles);
        out.array(mesh.edges);
        out.array(mesh.faces);
        out.array(mesh.curves);
        out.array(mesh.roundFaces);
        out.array(mesh.roundEdges);
    }
    for (const auto& part : scene.parts) {
        out.array(part.name);
        out.array(part.group);
        out.pod(part.mesh);
        out.pod(part.transform);
        out.pod(part.color);
    }
    out.stream.close();
    if (!out.stream) throw std::runtime_error("预览写入失败，磁盘空间可能不足。");
}

Document readScene(const std::string& source) {
    Reader in(source);
    char signature[sizeof cacheVersion];
    in.bytes(signature, sizeof signature);
    if (!std::memcmp(signature, errorMark, sizeof errorMark)) {
        std::string message(std::min<size_t>(in.remaining, 4096), '\0');
        in.bytes(message.data(), message.size());
        throw std::runtime_error(message);
    }
    if (std::memcmp(signature, cacheVersion, sizeof signature)) invalid();
    Document d;
    auto& scene = d.scene;
    in.array(scene.format);
    in.array(scene.unit);
    in.array(scene.note);
    uint32_t meshes, parts;
    in.pod(meshes);
    in.pod(parts);
    if (!meshes || !parts || meshes > maxItems || parts > maxItems ||
        meshes * 28ull + parts * 88ull > in.remaining) invalid();
    scene.meshes.resize(meshes);
    scene.parts.resize(parts);
    for (auto& mesh : scene.meshes) {
        in.array(mesh.vertices);
        in.array(mesh.triangles);
        in.array(mesh.edges);
        if (mesh.triangles.size() % 3 || mesh.edges.size() % 2) invalid();
        in.array(mesh.faces, mesh.triangles.size() / 3);
        in.array(mesh.curves, mesh.edges.size() / 2);
        in.array(mesh.roundFaces,mesh.faces.size());
        in.array(mesh.roundEdges,mesh.curves.size());
        validateFeatures(mesh);
        for (auto i : mesh.triangles) if (i >= mesh.vertices.size()) invalid();
        for (const auto& v : mesh.vertices) if (!finite(v.position) || !finite(v.normal)) invalid();
        for (auto p : mesh.edges) if (!finite(p)) invalid();
    }
    d.boxes.reserve(parts);
    for (auto& part : scene.parts) {
        in.array(part.name);
        in.array(part.group);
        in.pod(part.mesh);
        in.pod(part.transform);
        in.pod(part.color);
        if (part.mesh >= meshes || !finite(part.color)) invalid();
        for (int i = 0; i < 4; ++i) {
            if (!finite(glm::vec3(part.transform[i])) || part.transform[i][3] != float(i == 3)) invalid();
        }
        const auto& mesh = scene.meshes[part.mesh];
        d.triangleCount += mesh.triangles.size() / 3;
        d.lineCount += mesh.edges.size() / 2;
        Box b;
        for (const auto& v : mesh.vertices) b.add(glm::vec3(part.transform * glm::vec4(v.position, 1)));
        for (auto p : mesh.edges) b.add(glm::vec3(part.transform * glm::vec4(p, 1)));
        if (!b.valid() || !finite(b.low) || !finite(b.high)) invalid();
        d.boxes.push_back(b);
        d.bounds.add(b);
    }
    if (in.remaining || (!d.triangleCount && !d.lineCount) || d.bounds.span() <= 0) invalid();
    return d;
}
} // namespace ql
