#include "model.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <assimp/Importer.hpp>
#include <assimp/IOSystem.hpp>
#include <assimp/IOStream.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <glm/gtc/matrix_transform.hpp>
#include "file_access.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#ifdef __APPLE__
#include <locale>
#include <sstream>
#endif

namespace ql {
namespace {
namespace fs = std::filesystem;
using std::string;
using std::string_view;
using glm::vec3;
using glm::u8vec4;
using std::runtime_error;

constexpr size_t maxFaces = 12000000;
constexpr uint32_t missing = UINT32_MAX;

bool finite(vec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

vec3 faceNormal(vec3 a, vec3 b, vec3 c) {
    const auto n = glm::cross(glm::dvec3(b) - glm::dvec3(a), glm::dvec3(c) - glm::dvec3(a));
    const double length = glm::length(n);
    return length > 0 ? vec3(n / length) : vec3(0);
}

// Weld positions only for finding adjacency. Render vertices keep hard normals
// and material seams. Canonicalize signed zero before hashing binary STL data.
uint32_t positionHash(vec3 p) {
    uint32_t h = 0;
    for (int i = 0; i < 3; ++i) {
        uint32_t bits = 0;
        if (p[i] != 0) std::memcpy(&bits, &p[i], sizeof(bits));
        h = (h ^ bits) * 0x9e3779b1u;
        h ^= h >> 16;
    }
    return h;
}

void featureEdges(Mesh& mesh) {
    const auto& v = mesh.vertices;
    const auto& t = mesh.triangles;
    if (t.empty()) return;
    std::vector<uint32_t> welded(v.size());
    {
        std::vector<uint32_t> slots(v.size() * 3 / 2 + 1, missing);
        for (uint32_t i = 0; i < v.size(); ++i) {
            const auto p = v[i].position;
            size_t k = positionHash(p) % slots.size();
            while (slots[k] != missing && v[slots[k]].position != p)
                if (++k == slots.size()) k = 0;
            if (slots[k] == missing) slots[k] = i;
            welded[i] = slots[k];
        }
    }
    // Store the first directed edge's offset in the index buffer. The two high
    // bits indicate a smooth pair or a crease (also for non-manifold edges).
    constexpr uint32_t smooth = 1u << 30, crease = 1u << 31, mask = smooth - 1;
    std::vector<uint32_t> table(t.size() * 3 / 2 + 1, missing);
    auto key = [&](uint32_t i) {
        const uint32_t a = welded[t[i]], b = welded[t[i % 3 == 2 ? i - 2 : i + 1]];
        return (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
    };
    auto normal = [&](uint32_t i) {
        i -= i % 3;
        return faceNormal(v[t[i]].position, v[t[i+1]].position, v[t[i+2]].position);
    };
    for (uint32_t i = 0; i < t.size(); ++i) {
        const auto edge = key(i);
        const uint64_t hash = (edge ^ (edge >> 29)) * 0x9e3779b97f4a7c15ULL;
        size_t k = (hash >> 16) % table.size();
        while (table[k] != missing && key(table[k] & mask) != edge)
            if (++k == table.size()) k = 0;
        auto& entry = table[k];
        if (entry == missing) entry = i;
        else if ((entry & ~mask) || glm::dot(normal(entry), normal(i)) < 0.8660254f)
            entry = (entry & mask) | crease;
        else entry |= smooth;
    }
    for (auto entry : table) {
        if (entry == missing || (entry & smooth)) continue;
        const auto edge = key(entry & mask);
        mesh.edges.push_back(v[edge >> 32].position);
        mesh.edges.push_back(v[uint32_t(edge)].position);
    }
}

void addFacet(Mesh& mesh, vec3 a, vec3 b, vec3 c, u8vec4 color = u8vec4(0)) {
    if (!finite(a) || !finite(b) || !finite(c)) throw runtime_error("STL 含无效顶点坐标");
    auto n = faceNormal(a, b, c);
    if (n == vec3(0)) return;
    if (mesh.triangles.size() >= maxFaces * 3) throw runtime_error("STL 面数过多，请先简化模型");
    for (auto p : {a, b, c}) {
        mesh.triangles.push_back(uint32_t(mesh.vertices.size()));
        mesh.vertices.push_back({p, n, color});
    }
}

void binaryStl(std::ifstream& input, string_view header, uint32_t count, Mesh& mesh) {
    if (count > maxFaces) throw runtime_error("STL 面数过多，请先简化模型");
    mesh.vertices.reserve(3 * count);
    mesh.triangles.reserve(3 * count);
    const auto pos = header.find("COLOR=");
    const bool magics = pos != string_view::npos && pos + 10 <= header.size();
    u8vec4 base(0);
    if (magics) base = u8vec4(header[pos+6], header[pos+7], header[pos+8], 255);
    std::array<char, 50 * 2048> block;
    while (count) {
        const auto amount = std::min(count, 2048u);
        if (!input.read(block.data(), amount * 50)) throw runtime_error("STL 数据不完整");
        for (unsigned i = 0; i < amount; ++i) {
            // Little-endian records are not necessarily float-aligned.
            const auto* record = block.data() + 50 * i;
            vec3 p[3];
            for (int j = 0; j < 3; ++j) std::memcpy(&p[j].x, record + 12 * (j+1), 12);
            uint16_t attr;
            std::memcpy(&attr, record + 48, 2);
            auto color = base;
            if (bool(attr & 0x8000) != magics) {
                auto channel = [&](int shift) { return ((attr >> shift) & 31) * 255 / 31; };
                color = u8vec4(channel(magics ? 0 : 10), channel(5), channel(magics ? 10 : 0), 255);
            }
            addFacet(mesh, p[0], p[1], p[2], color);
        }
        count -= amount;
    }
}

void asciiStl(string_view data, Mesh& mesh) {
    constexpr string_view spaces = " \t\r\n\f\v";
    auto token = [&]() {
        auto start = data.find_first_not_of(spaces);
        if (start == string_view::npos) { data = {}; return string_view{}; }
        data.remove_prefix(start);
        const auto word = data.substr(0, data.find_first_of(spaces));
        data.remove_prefix(word.size());
        return word;
    };
    auto is = [](string_view word, string_view target) {
        return word.size() == target.size() && std::equal(word.begin(), word.end(), target.begin(),
            [](unsigned char a, char b) { return (a | 32) == b; });
    };
    auto expect = [&](string_view s) {
        if (!is(token(), s)) throw runtime_error("ASCII STL 结构不完整，缺少 " + string(s));
    };
#ifdef __APPLE__
    // Some Apple libc++ versions only provide integer from_chars overloads.
    std::istringstream number;
    number.imbue(std::locale::classic());
#endif
    auto vector = [&]() {
        vec3 v;
        for (int i = 0; i < 3; ++i) {
            auto s = token();
#ifdef __APPLE__
            if (s.empty()) throw runtime_error("ASCII STL 缺少坐标");
            number.clear();
            number.str(string(s));
            if (!(number >> v[i]) || !number.eof())
#else
            if (!s.empty() && s.front() == '+') s.remove_prefix(1);
            if (s.empty()) throw runtime_error("ASCII STL 缺少坐标");
            auto result = std::from_chars(s.data(), s.data()+s.size(), v[i]);
            if (result.ec != std::errc{} || result.ptr != s.data()+s.size())
#endif
                throw runtime_error("ASCII STL 数值格式错误");
        }
        return v;
    };
    if (data.substr(0,3) == "\xef\xbb\xbf") data.remove_prefix(3);
    bool inside = false;
    while (true) {
        auto s = token();
        if (s.empty()) break;
        if (is(s, inside ? "endsolid" : "solid")) {
            inside = !inside;
            data.remove_prefix(std::min(data.size(), data.find_first_of("\r\n")));
            continue;
        }
        if (!inside || !is(s,"facet")) throw runtime_error("无法识别 STL，文件可能损坏或格式不符");
        expect("normal"); vector();
        expect("outer"); expect("loop");
        vec3 p[3];
        for (auto& v : p) { expect("vertex"); v = vector(); }
        expect("endloop"); expect("endfacet");
        addFacet(mesh, p[0], p[1], p[2]);
    }
    if (inside) throw runtime_error("ASCII STL 不完整，缺少 endsolid");
}

Scene stl(const fs::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() < 0) throw runtime_error("无法读取 STL 文件");
    const uint64_t size = input.tellg();
    input.seekg(0);
    std::array<char, 84> header{};
    input.read(header.data(), std::min<uint64_t>(84, size));
    uint32_t count;
    std::memcpy(&count, header.data()+80, 4);
    const auto expected = 84 + 50ull * count;
    Scene scene;
    scene.format = "STL";
    auto& mesh = scene.meshes.emplace_back();
    if (size == expected || (count && size > expected && size - expected < 50)) {
        binaryStl(input, {header.data(), 80}, count, mesh);
    } else {
        if (size < 15 || std::memchr(header.data(), 0, std::min<uint64_t>(84, size)))
            throw runtime_error("STL 文件不完整或面数与数据长度不符");
        if (size > 2ull * 1024 * 1024 * 1024) throw runtime_error("ASCII STL 过大，请转换为二进制 STL");
        string text(size, '\0');
        input.seekg(0);
        if (!input.read(text.data(), size)) throw runtime_error("读取 ASCII STL 失败");
        asciiStl(text, mesh);
    }
    if (mesh.triangles.empty()) throw runtime_error("STL 中没有有效三角面");
    featureEdges(mesh);
    scene.parts.push_back({path.stem().u8string(), {}, 0});
    return scene;
}

// Assimp receives only a virtual basename. Resolve allowed sidecars one
// component at a time relative to the model's directory, without symlinks.
class ReadStream final : public Assimp::IOStream {
    files::Input input;
public:
    explicit ReadStream(files::Input file) : input(std::move(file)) {}
    size_t Read(void* out, size_t n, size_t count) override { return std::fread(out,n,count,input.stream.get()); }
    size_t Write(const void*, size_t, size_t) override { return 0; }
    aiReturn Seek(size_t offset, aiOrigin origin) override {
        int mode = origin == aiOrigin_END ? SEEK_END : origin == aiOrigin_CUR ? SEEK_CUR : SEEK_SET;
#ifdef _WIN32
        return _fseeki64(input.stream.get(), static_cast<int64_t>(offset), mode) ? aiReturn_FAILURE : aiReturn_SUCCESS;
#else
        return std::fseek(input.stream.get(), static_cast<long>(offset), mode) ? aiReturn_FAILURE : aiReturn_SUCCESS;
#endif
    }
    size_t Tell() const override {
#ifdef _WIN32
        return _ftelli64(input.stream.get());
#else
        return std::ftell(input.stream.get());
#endif
    }
    size_t FileSize() const override { return input.size; }
    void Flush() override {}
};

class ModelIO final : public Assimp::IOSystem {
    fs::path source;
    files::Directory directory;
    string alias;
    string format;
    ReadStream* read(string name) const try {
        std::replace(name.begin(), name.end(), '\\', '/');
        files::Input input;
        if (name == alias) {
            input = files::openModel(source);
        } else {
            const auto rel = fs::u8path(name);
            auto suffix = rel.extension().u8string();
            for (auto& c : suffix) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (!(format == "obj" && suffix == ".mtl") &&
                !((format == "gltf" || format == "glb") && suffix == ".bin")) return nullptr;
            input = directory.open(rel);
        }
        if (!input.stream || !input.size) return nullptr;
        return new ReadStream(std::move(input));
    } catch (const fs::filesystem_error&) {
        return nullptr;
    }
public:
    ModelIO(fs::path path, string name, string ext)
        : source(std::move(path)), directory(source.parent_path()), alias(std::move(name)), format(std::move(ext)) {}
    bool Exists(const char* path) const override {
        std::unique_ptr<ReadStream> file(read(path));
        return bool(file);
    }
    char getOsSeparator() const override { return '/'; }
    Assimp::IOStream* Open(const char* path, const char* mode) override {
        return mode && mode[0] == 'r' && !std::strchr(mode, '+') ? read(path) : nullptr;
    }
    void Close(Assimp::IOStream* stream) override { delete stream; }
};

// Assimp 5.3 leaves 3MF coordinates in the source units. Read only the
// document header and limit total uncompressed size before invoking Assimp.
float threeMfScale(const fs::path& path) {
    files::ArchiveLocale locale;
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    auto* a = reader.get();
    if (!a) throw std::bad_alloc{};
    archive_read_support_format_zip_seekable(a);
#ifdef _WIN32
    if (archive_read_open_filename_w(a, path.c_str(), 65536) != ARCHIVE_OK)
#else
    if (archive_read_open_filename(a, path.c_str(), 65536) != ARCHIVE_OK)
#endif
        throw runtime_error("3MF 压缩包无法打开");
    archive_entry* entry;
    int status;
    uint64_t total = 0;
    int models = 0;
    float scale = 0;
    while ((status = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
        const auto bytes = archive_entry_size(entry);
        if (bytes < 0 || uint64_t(bytes) > (1ull << 30) - total)
            throw runtime_error("3MF 解压后过大，请先简化模型");
        total += bytes;
        const auto* name = archive_entry_pathname_utf8(entry);
        if (!name || fs::u8path(name).extension() != ".model") continue;
        ++models;
        std::array<char, 16384> buffer;
        auto n = archive_read_data(a, buffer.data(), buffer.size());
        if (n <= 0) throw runtime_error("3MF 模型数据损坏");
        string_view xml(buffer.data(), n);
        auto start = xml.find("<model");
        if (start == string_view::npos) continue;
        xml.remove_prefix(start + 6);
        auto end = xml.find('>');
        if (end == string_view::npos) continue;
        xml = xml.substr(0, end);
        auto unit = xml.find("unit");
        if (unit == string_view::npos) { scale = 1; continue; }
        auto quote = xml.find_first_of("\"'", unit+4);
        if (quote == string_view::npos) continue;
        auto value = xml.substr(quote+1, xml.find(xml[quote],quote+1)-quote-1);
        if (value == "millimeter") scale = 1;
        if (value == "centimeter") scale = 10;
        if (value == "meter") scale = 1000;
        if (value == "micron") scale = 0.001f;
        if (value == "inch") scale = 25.4f;
        if (value == "foot") scale = 304.8f;
    }
    if (status != ARCHIVE_EOF) throw runtime_error("3MF 压缩包不完整");
    return models == 1 ? scale : 0;
}

vec3 xyz(aiVector3D v) { return {v.x, v.y, v.z}; }
vec3 rgb(aiColor4D c, bool linear) {
    vec3 color(c.r, c.g, c.b);
    if (!finite(color)) return steel;
    color = glm::clamp(color, 0.f, 1.f);
    if (linear) for (int i = 0; i < 3; ++i) {
        float x = color[i];
        color[i] = x <= 0.0031308f ? 12.92f*x : 1.055f*std::pow(x,1.f/2.4f)-0.055f;
    }
    return color;
}

Mesh convert(const aiMesh& input, bool linear) {
    Mesh mesh;
    if (input.mNumVertices > maxFaces*3 || input.mNumFaces > maxFaces)
        throw runtime_error("网格过大，请先简化模型");
    mesh.vertices.reserve(input.mNumVertices);
    mesh.triangles.reserve(3 * input.mNumFaces);
    for (unsigned i = 0; i < input.mNumVertices; ++i) {
        Vertex vertex;
        vertex.position = xyz(input.mVertices[i]);
        if (!finite(vertex.position)) throw runtime_error("网格含无效顶点坐标");
        if (input.HasNormals()) {
            auto n = xyz(input.mNormals[i]);
            auto len = glm::length(n);
            if (len > 0 && std::isfinite(len)) vertex.normal = n / len;
        }
        if (input.HasVertexColors(0))
            vertex.color = u8vec4(rgb(input.mColors[0][i], linear)*255.f+0.5f, 255);
        mesh.vertices.push_back(vertex);
    }
    for (unsigned i = 0; i < input.mNumFaces; ++i) {
        auto& f = input.mFaces[i];
        for (unsigned j = 0; j < f.mNumIndices; ++j)
            if (f.mIndices[j] >= mesh.vertices.size()) throw runtime_error("网格顶点索引越界");
        if (f.mNumIndices == 2) {
            for (int j : {0,1}) mesh.edges.push_back(mesh.vertices[f.mIndices[j]].position);
        } else if (f.mNumIndices == 3) {
            auto vertex = [&](int j) -> Vertex& { return mesh.vertices[f.mIndices[j]]; };
            auto n = faceNormal(vertex(0).position, vertex(1).position, vertex(2).position);
            if (n == vec3(0)) continue;
            for (int j : {0,1,2}) {
                if (vertex(j).normal == vec3(0)) vertex(j).normal = n;
                mesh.triangles.push_back(f.mIndices[j]);
            }
        }
    }
    featureEdges(mesh);
    if (mesh.triangles.empty()) std::vector<Vertex>().swap(mesh.vertices);
    return mesh;
}

Scene readExchange(const fs::path& path, const string& ext) {
    Scene scene;
    scene.format = ext == "gltf" ? "glTF" : ext;
    if (ext != "gltf") for (char& c : scene.format) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    const bool gltf = ext == "gltf" || ext == "glb";
    float scale = gltf || ext == "dae" ? 1000.f : ext == "3mf" ? threeMfScale(path) : 0.f;
    if (scale) scene.unit = "mm";
    else scale = 1;
    Assimp::Importer reader;
    const string alias = path.stem().u8string() + "." + ext;
    reader.SetIOHandler(new ModelIO(path, alias, ext));
    const auto* data = reader.ReadFile(alias, aiProcess_Triangulate | aiProcess_GenNormals |
                                            aiProcess_ValidateDataStructure);
    if (!data || !data->mRootNode || !data->mNumMeshes) {
        if (gltf) throw runtime_error(scene.format + " 导入失败，请检查模型是否完整，外部 .bin 文件须位于模型目录或子目录内");
        if (ext == "ply") throw runtime_error("PLY 导入失败，请检查文件是否完整且包含网格面，暂不支持纯点云");
        throw runtime_error(scene.format + " 导入失败，请检查文件完整性、几何内容及同目录的配套资源");
    }
    std::vector<uint32_t> ids(data->mNumMeshes, missing);
    for (unsigned i = 0; i < data->mNumMeshes; ++i) {
        auto mesh = convert(*data->mMeshes[i], gltf);
        if (mesh.triangles.empty() && mesh.edges.empty()) continue;
        ids[i] = scene.meshes.size();
        scene.meshes.push_back(std::move(mesh));
    }
    auto visit = [&](auto&& self, const aiNode& node, glm::mat4 parent, string group, int depth) -> void {
        if (depth > 256) throw runtime_error("模型装配层级过深");
        glm::mat4 local(1.f);
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) local[j][i] = node.mTransformation[i][j];
        auto world = parent * local;
        for (int j = 0; j < 4; ++j) if (!finite(vec3(world[j])) || !std::isfinite(world[j].w))
            throw runtime_error("装配变换矩阵无效");
        string name = node.mName.C_Str();
        for (unsigned i = 0; i < node.mNumMeshes; ++i) {
            auto idx = node.mMeshes[i];
            if (idx >= ids.size()) throw runtime_error("装配网格索引越界");
            if (ids[idx] == missing) continue;
            auto& src = *data->mMeshes[idx];
            Part part;
            part.mesh = ids[idx];
            part.transform = world;
            part.name = name.empty() || name.front() == '<' ? src.mName.C_Str() : name;
            if (part.name.empty()) part.name = path.stem().u8string();
            part.group = group;
            if (src.mMaterialIndex < data->mNumMaterials) {
                auto& mat = *data->mMaterials[src.mMaterialIndex];
                aiColor4D c;
                if (mat.Get(AI_MATKEY_BASE_COLOR,c) == AI_SUCCESS ||
                    mat.Get(AI_MATKEY_COLOR_DIFFUSE,c) == AI_SUCCESS) part.color = rgb(c, gltf);
            }
            scene.parts.push_back(std::move(part));
        }
        if (!name.empty() && name != alias && name != "ROOT" && name.front() != '<')
            group += (group.empty() ? "" : " / ") + name;
        for (unsigned i = 0; i < node.mNumChildren; ++i)
            self(self, *node.mChildren[i], world, group, depth+1);
    };
    visit(visit, *data->mRootNode, glm::scale(glm::mat4(1), vec3(scale)), {}, 0);
    if (scene.parts.empty()) throw runtime_error("模型中没有可显示的三角面或线段，暂不支持纯点云");
    return scene;
}
} // namespace

Scene importMesh(const std::string& path, const std::string& ext) {
    try {
        auto file = fs::canonical(fs::u8path(path));
        if (!fs::is_regular_file(file)) throw runtime_error("请选择普通模型文件");
        if (ext == "stl") return stl(file);
        return readExchange(file, ext);
    } catch (const fs::filesystem_error&) {
        throw runtime_error("模型文件不存在或无法访问");
    } catch (const std::bad_alloc&) {
        throw runtime_error("内存不足，请先简化模型");
    }
}
} // namespace ql
