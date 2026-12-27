#include "io.hpp"

#include <algorithm>
#include <cstring>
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
    explicit Writer(const std::string& path) : stream(path, std::ios::binary | std::ios::trunc) {}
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
    explicit Reader(const std::string& path) : stream(path, std::ios::binary | std::ios::ate) {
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
    template<class T> void array(T& v) {
        using Item = typename T::value_type;
        static_assert(std::is_trivially_copyable_v<Item>);
        uint32_t n;
        pod(n);
        if (n > remaining / sizeof(Item) || (sizeof(Item) == 1 && n > maxString)) invalid();
        v.resize(n);
        bytes(v.data(), n * sizeof(Item));
    }
};

bool finite(glm::vec3 p) {
    return glm::all(glm::lessThan(glm::abs(p), glm::vec3(1e16f)));
}
} // namespace

void saveScene(const std::string& target, const Scene& scene) {
    if (scene.meshes.empty() || scene.parts.empty()) throw std::runtime_error("文件内没有可显示的面或线段。");
    if (scene.meshes.size() > maxItems || scene.parts.size() > maxItems)
        throw std::runtime_error("装配实例数量过多，请分组导出后再试。");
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
        meshes * 12ull + parts * 88ull > in.remaining) invalid();
    scene.meshes.resize(meshes);
    scene.parts.resize(parts);
    for (auto& mesh : scene.meshes) {
        in.array(mesh.vertices);
        in.array(mesh.triangles);
        in.array(mesh.edges);
        if (mesh.triangles.size() % 3 || mesh.edges.size() % 2) invalid();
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
