#include "load.hpp"
#include "formats.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace fs = std::filesystem;
namespace ql {
std::string binDir() {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    auto n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (!n || n == path.size()) throw std::runtime_error("找不到轻览 3D 安装位置。");
    path.resize(n);
    return fs::path(path).parent_path().u8string();
#elif defined(__APPLE__)
    uint32_t n = 0;
    _NSGetExecutablePath(nullptr, &n);
    std::vector<char> path(n);
    if (_NSGetExecutablePath(path.data(), &n)) throw std::runtime_error("找不到轻览 3D 安装位置。");
    return fs::canonical(path.data()).parent_path().u8string();
#else
    return fs::read_symlink("/proc/self/exe").parent_path().u8string();
#endif
}

std::string asset(const std::string& file) {
    auto root = fs::u8path(binDir());
    for (const auto& dir : {root / "assets", root / "../Resources/share/qinglan3d",
                            root / "../share/qinglan3d", root / "../../share/qinglan3d"}) {
        std::error_code ec;
        if (fs::is_regular_file(dir / file, ec)) return (dir / file).lexically_normal().u8string();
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
fs::path cacheDir() { return fs::u8path(g_get_user_cache_dir()) / profile / "models"; }

void trimCache(uint64_t limit) {
    struct Entry { fs::path path; fs::file_time_type time; uintmax_t size; };
    std::vector<Entry> entries;
    uintmax_t total = 0;
    std::error_code ec;
    fs::directory_iterator it(cacheDir(), ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        auto name = it->path().filename().u8string();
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

struct FileKey {
    uint64_t size = 0;
    std::string revision; // File identity, size and last write time.
    std::string hash;     // Also includes the metadata change time and path.
};

FileKey keyFor(const std::string& path, bool fine) {
    FileKey key;
    std::string id = cacheVersion;
    id += fine ? ":fine:" : ":fast:";
    auto field = [&](uint64_t v) { id += std::to_string(v) + ":"; };
    constexpr auto unreadable = "无法读取这个文件，请确认它仍在原位置且有读取权限。";
#ifdef _WIN32
    auto file = CreateFileW(fs::u8path(path).c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error(unreadable);
    BY_HANDLE_FILE_INFORMATION st{};
    FILE_BASIC_INFO basic{};
    bool ok = GetFileType(file) == FILE_TYPE_DISK && GetFileInformationByHandle(file, &st) &&
              GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof basic);
    CloseHandle(file);
    if (!ok || (st.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) throw std::runtime_error(unreadable);
    key.size = (uint64_t(st.nFileSizeHigh) << 32) | st.nFileSizeLow;
    field(st.dwVolumeSerialNumber);
    field((uint64_t(st.nFileIndexHigh) << 32) | st.nFileIndexLow);
    field(key.size);
    field(basic.LastWriteTime.QuadPart);
    key.revision = id;
    field(basic.ChangeTime.QuadPart);
#else
    struct stat st{};
    if (stat(path.c_str(), &st) || !S_ISREG(st.st_mode) || g_access(path.c_str(), R_OK))
        throw std::runtime_error(unreadable);
    key.size = st.st_size;
    field(st.st_dev); field(st.st_ino); field(key.size);
#ifdef __APPLE__
    const auto m = st.st_mtimespec, c = st.st_ctimespec;
#else
    const auto m = st.st_mtim, c = st.st_ctim;
#endif
    field(m.tv_sec); field(m.tv_nsec);
    key.revision = id;
    field(c.tv_sec); field(c.tv_nsec);
#endif
    if (!key.size) throw std::runtime_error("文件为空，无法显示模型。");
    id += path;
    auto text = g_compute_checksum_for_string(G_CHECKSUM_SHA256, id.data(), id.size());
    key.hash = text;
    g_free(text);
    return key;
}

struct Temporary {
    std::string path;
    explicit Temporary(const fs::path& dir) {
#ifdef _WIN32
        constexpr int flags = O_RDWR | O_BINARY | O_NOINHERIT;
#else
        constexpr int flags = O_RDWR | O_CLOEXEC;
#endif
        path = (dir / "ql-XXXXXX").u8string();
        int fd = g_mkstemp_full(path.data(), flags, 0600);
        if (fd == -1) {
            path = (fs::u8path(g_get_tmp_dir()) / "ql-XXXXXX").u8string();
            fd = g_mkstemp_full(path.data(), flags, 0600);
        }
        if (fd == -1) throw std::runtime_error("无法创建临时文件，请检查磁盘空间和权限。");
        g_close(fd, nullptr);
    }
    ~Temporary() { if (!path.empty()) g_unlink(path.c_str()); }
};

Document runReader(const std::string& path, const std::string& tmp, bool fine, GCancellable* cancel) {
    auto reader = binDir() + "/qinglan3d-reader";
#ifdef _WIN32
    reader += ".exe";
    auto owner = std::to_string(GetCurrentProcessId());
#else
    auto owner = std::to_string(getpid());
#endif
    GError* error = nullptr;
    auto flags = GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    std::unique_ptr<GSubprocess, decltype(&g_object_unref)> process(
        g_subprocess_new(flags, &error, reader.c_str(), path.c_str(), tmp.c_str(), fine ? "fine" : "fast", owner.c_str(), nullptr),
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
    if (!g_subprocess_get_if_exited(process.get()))
        throw std::runtime_error("模型读取器意外退出。文件可能不完整，或模型超出可用内存。");
    const int code = g_subprocess_get_exit_status(process.get());
    if (code != 0 && code != 1)
        throw std::runtime_error("模型读取器无法启动。请确认已安装 Open CASCADE 和 Assimp 运行库。");
    return readScene(tmp);
}
} // namespace

void clearCache() { trimCache(0); }

Document loadDocument(const std::string& source, bool fine, bool refresh, GCancellable* cancel) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const std::string path = fs::absolute(fs::u8path(source)).lexically_normal().u8string();
    auto key = keyFor(path, fine);
    auto ext = suffix(path);
    // Formats with common external material/geometry references must be reread.
    const bool single = includes(cadFormats, ext) || ext == "sldprt" || ext == "stl" || ext == "ply" || ext == "3mf" || ext == "off";
    auto dir = cacheDir();
    bool cache = single && !g_getenv("QINGLAN3D_NO_CACHE") && !g_mkdir_with_parents(dir.u8string().c_str(), 0700);
    auto target = dir / (key.hash + ".qlm");
    Document doc;
    std::error_code ec;
    if (cache && !refresh && fs::is_regular_file(target, ec)) {
        try {
            doc = readScene(target.u8string());
            doc.cached = true;
            fs::last_write_time(target, fs::file_time_type::clock::now(), ec);
        } catch (const std::exception&) { /* A stale or damaged entry is rebuilt below. */ }
    }
    for (int attempt = 0; !doc.cached; ++attempt) {
        Temporary tmp(cache ? dir : fs::u8path(g_get_tmp_dir()));
        auto candidate = runReader(path, tmp.path, fine, cancel);
        auto after = keyFor(path, fine);
        if (after.hash != key.hash) {
            // Finder may update metadata while opening a document. Discard that
            // read and require a complete stable read before displaying or caching it.
            if (attempt || after.revision != key.revision)
                throw std::runtime_error("打开时文件发生变化，请重新打开。");
            if (g_cancellable_is_cancelled(cancel)) throw std::runtime_error("已取消打开。");
            key = std::move(after);
            target = dir / (key.hash + ".qlm");
            continue;
        }
        doc = std::move(candidate);
        if (cache && fs::file_size(fs::u8path(tmp.path), ec) <= maxEntry && !ec && !g_cancellable_is_cancelled(cancel)) {
            fs::rename(fs::u8path(tmp.path), target, ec);
            if (!ec) { tmp.path.clear(); trimCache(cacheLimit); }
        }
        break;
    }
    doc.path = path;
    doc.bytes = key.size;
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
