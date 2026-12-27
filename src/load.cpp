#include "load.hpp"
#include "formats.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fcntl.h>
#include <memory>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace ql {
std::string binDir() {
    return fs::read_symlink("/proc/self/exe").parent_path();
}

std::string asset(const std::string& file) {
    auto root = fs::path(binDir());
    for (const auto& dir : {root / "assets", root / "../share/qinglan3d", root / "../../share/qinglan3d"}) {
        std::error_code ec;
        if (fs::is_regular_file(dir / file, ec)) return (dir / file).lexically_normal();
    }
    return {};
}

std::string utf8(const std::string& s) {
    if (g_utf8_validate(s.data(), s.size(), nullptr)) return s;
    auto clean = g_utf8_make_valid(s.data(), s.size());
    std::string out(clean);
    g_free(clean);
    return out;
}

namespace {
constexpr auto cacheLimit = 512ull << 20;
constexpr auto maxEntry = cacheLimit / 2;
fs::path cacheDir() { return fs::path(g_get_user_cache_dir()) / "qinglan3d" / "models"; }

void trimCache(uint64_t limit) {
    struct Entry { fs::path path; fs::file_time_type time; uintmax_t size; };
    std::vector<Entry> entries;
    uintmax_t total = 0;
    std::error_code ec;
    fs::directory_iterator it(cacheDir(), ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        auto name = it->path().filename().string();
        if (name.size() != 68 || name.substr(64) != ".qlm" ||
            name.find_first_not_of("0123456789abcdef") != 64 || !it->is_regular_file(ec)) continue;
        auto size = it->file_size(ec);
        if (ec) continue;
        auto t = it->last_write_time(ec);
        if (ec) continue;
        entries.push_back({it->path(), t, size});
        total += size;
    }
    std::sort(entries.begin(), entries.end(), [](auto& a, auto& b) { return a.time < b.time; });
    for (const auto& e : entries) {
        if (limit && total <= limit) break;
        if (fs::remove(e.path, ec)) total -= e.size;
    }
}

std::string keyFor(const std::string& path, bool fine, uint64_t& size) {
    struct stat st{};
    if (stat(path.c_str(), &st) || !S_ISREG(st.st_mode) || access(path.c_str(), R_OK))
        throw std::runtime_error("无法读取这个文件，请确认它仍在原位置且有读取权限。");
    size = st.st_size;
    if (!size) throw std::runtime_error("文件为空，无法显示模型。");
    std::string id = cacheVersion;
    id += fine ? ":fine:" : ":fast:";
    for (uint64_t value : std::initializer_list<uint64_t>{st.st_dev, st.st_ino, size,
            uint64_t(st.st_mtim.tv_sec), uint64_t(st.st_mtim.tv_nsec),
            uint64_t(st.st_ctim.tv_sec), uint64_t(st.st_ctim.tv_nsec)}) id += std::to_string(value) + ":";
    id += path;
    auto text = g_compute_checksum_for_string(G_CHECKSUM_SHA256, id.data(), id.size());
    std::string key(text);
    g_free(text);
    return key;
}

struct Temporary {
    std::string path;
    explicit Temporary(const fs::path& dir) {
        path = dir / "ql-XXXXXX";
        int fd = g_mkstemp_full(path.data(), O_RDWR | O_CLOEXEC, 0600);
        if (fd == -1) {
            path = fs::path(g_get_tmp_dir()) / "ql-XXXXXX";
            fd = g_mkstemp_full(path.data(), O_RDWR | O_CLOEXEC, 0600);
        }
        if (fd == -1) throw std::runtime_error("无法创建临时文件，请检查磁盘空间和权限。");
        close(fd);
    }
    ~Temporary() { if (!path.empty()) unlink(path.c_str()); }
};

Document runReader(const std::string& path, const std::string& tmp, bool fine, GCancellable* cancel) {
    auto reader = binDir() + "/qinglan3d-reader";
    GError* error = nullptr;
    auto flags = GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    std::unique_ptr<GSubprocess, decltype(&g_object_unref)> process(
        g_subprocess_new(flags, &error, reader.c_str(), path.c_str(), tmp.c_str(), fine ? "fine" : "fast", nullptr),
        &g_object_unref);
    if (!process) {
        std::string why = error->message;
        g_error_free(error);
        throw std::runtime_error("无法启动模型读取器。请检查程序安装是否完整。\n" + why);
    }
    if (!g_subprocess_wait(process.get(), cancel, &error)) {
        g_clear_error(&error);
        g_subprocess_force_exit(process.get());
        g_subprocess_wait(process.get(), nullptr, nullptr);
        throw std::runtime_error("已取消打开。");
    }
    if (g_subprocess_get_if_signaled(process.get()))
        throw std::runtime_error("模型读取器意外退出。文件可能不完整，或模型超出可用内存。");
    if (g_subprocess_get_exit_status(process.get()) > 1)
        throw std::runtime_error("模型读取器无法启动。请确认已安装 Open CASCADE 和 Assimp 运行库。");
    return readScene(tmp);
}
} // namespace

void clearCache() { trimCache(0); }

Document loadDocument(const std::string& source, bool fine, bool refresh, GCancellable* cancel) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const std::string path = fs::absolute(source).lexically_normal();
    uint64_t bytes = 0;
    auto key = keyFor(path, fine, bytes);
    auto ext = suffix(path);
    // Formats with common external material/geometry references must be reread.
    const bool single = includes(cadFormats, ext) || ext == "sldprt" || ext == "stl" || ext == "ply" || ext == "3mf" || ext == "off";
    auto dir = cacheDir();
    bool cache = single && !g_getenv("QINGLAN3D_NO_CACHE") && !g_mkdir_with_parents(dir.c_str(), 0700);
    auto target = dir / (key + ".qlm");
    Document doc;
    std::error_code ec;
    if (cache && !refresh && fs::is_regular_file(target, ec)) {
        try {
            doc = readScene(target);
            doc.cached = true;
            fs::last_write_time(target, fs::file_time_type::clock::now(), ec);
        } catch (const std::exception&) { /* A stale or damaged entry is rebuilt below. */ }
    }
    if (!doc.cached) {
        Temporary tmp(cache ? dir : fs::path(g_get_tmp_dir()));
        doc = runReader(path, tmp.path, fine, cancel);
        if (key != keyFor(path, fine, bytes)) throw std::runtime_error("打开时文件发生变化，请重新打开。");
        if (cache && fs::file_size(tmp.path, ec) <= maxEntry && !ec && !g_cancellable_is_cancelled(cancel)) {
            fs::rename(tmp.path, target, ec);
            if (!ec) { tmp.path.clear(); trimCache(cacheLimit); }
        }
    }
    doc.path = path;
    doc.bytes = bytes;
    for (auto& part : doc.scene.parts) {
        part.name = utf8(part.name);
        part.group = utf8(part.group);
    }
    doc.scene.format = utf8(doc.scene.format);
    doc.scene.note = utf8(doc.scene.note);
    doc.scene.unit = utf8(doc.scene.unit);
    doc.seconds = std::chrono::duration<double>(Clock::now() - start).count();
    return doc;
}
} // namespace ql
