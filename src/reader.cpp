#include "formats.hpp"
#include "io.hpp"
#include "startup.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#include <signal.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#elif defined(__APPLE__)
#include <sys/event.h>
#include <thread>
#endif
#endif

namespace {
std::string identify(const std::string& path) {
    auto ext = ql::suffix(path);
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (!file) throw std::runtime_error("无法读取文件，请检查位置和访问权限。");
    std::array<char,4096> raw{};
    file.read(raw.data(), raw.size());
    auto n = size_t(file.gcount());
    if (!n) throw std::runtime_error("文件为空，无法显示模型。");
    std::string_view s(raw.data(), n);
    // Prefer a strong content signature to the name, including files renamed to .ep.
    if (s.find("ISO-10303-21;") != s.npos) {
        if (s.find("IFC2X") != s.npos || s.find("IFC4") != s.npos)
            throw std::runtime_error("暂不支持 IFC 建筑模型。请先导出为 STEP、GLB 或 OBJ。");
        return "step";
    }
    if (s.find("CASCADE Topology V") != s.npos) return "brep";
    if (s.substr(0,4) == "glTF") return "glb";
    if (s.substr(0,4) == "ply\n" || s.substr(0,5) == "ply\r\n") return "ply";
    if (s.substr(0,18) == "Kaydara FBX Binary") return "fbx";
    if (s.substr(0,2) == "PK" && (ext == "stp" || ext == "step")) return "stpz";
    if (ql::includes(ql::swFormats,ext) || ql::includes(ql::cadFormats,ext) || ql::includes(ql::meshFormats,ext)) return ext;
    if (n >= 84) {
        uint32_t count = 0;
        std::memcpy(&count, raw.data() + 80, 4);
        if (count && 84ull + 50ull * count == std::filesystem::file_size(std::filesystem::u8path(path))) return "stl";
    }
    std::string text(s);
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    if (text.find("solid") < 64 && text.find("facet") != text.npos && text.find("vertex") != text.npos) return "stl";
    if (n >= 80 && s[72]=='S' && (s[79]=='1' || (n>80 && s[80]=='1'))) return "iges";
    if (ext == "eprt" || ext == "easm" || ext == "edrw" || ext == "edrwz" || ext == "eprtz" || ext == "easmz")
        throw std::runtime_error("这是 eDrawings 专有文件。请从源 CAD 软件导出 STEP 或 STL，再打开导出的模型。");
    if (ext == "ep")
        throw std::runtime_error("未能识别 .ep 的实际格式。请确认生成它的软件，或从原软件导出 STEP 或 STL。");
    throw std::runtime_error("暂不支持此格式。建议用建模软件导出 STEP、STL 或 GLB 后再打开。");
}

uint64_t memoryBudget(uint64_t ram) {
    return std::clamp<uint64_t>(ram * 3 / 4, 1ull<<30, 10ull<<30);
}

void limitResources(unsigned long parent) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    // The OS owns both handles until this short-lived process terminates.
    if (parent) {
        HANDLE owner = OpenProcess(SYNCHRONIZE, FALSE, parent), wait = nullptr;
        if (!owner) ExitProcess(2);
        RegisterWaitForSingleObject(&wait, owner, [](PVOID, BOOLEAN) { ExitProcess(2); },
                                    nullptr, INFINITE, WT_EXECUTEONLYONCE);
    }
    MEMORYSTATUSEX ram{};
    ram.dwLength = sizeof ram;
    if (GlobalMemoryStatusEx(&ram)) {
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        info.ProcessMemoryLimit = memoryBudget(ram.ullTotalPhys);
        if (job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info))
            AssignProcessToJobObject(job, GetCurrentProcess());
    }
#else
#ifdef __linux__
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (parent && parent != static_cast<unsigned long>(getppid())) _exit(2);
#elif defined(__APPLE__)
    if (parent) {
        int queue = kqueue();
        struct kevent event;
        EV_SET(&event, parent, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
        if (queue >= 0 && kevent(queue, &event, 1, nullptr, 0, nullptr) == 0) {
            std::thread([queue] {
                struct kevent notice;
                if (kevent(queue, nullptr, 0, &notice, 1, nullptr) == 1) _exit(2);
                close(queue);
            }).detach();
        } else if (queue >= 0) close(queue);
        if (parent != static_cast<unsigned long>(getppid())) _exit(2);
    }
#endif
    const auto pages = sysconf(_SC_PHYS_PAGES), pageSize = sysconf(_SC_PAGESIZE);
    rlimit lim{};
    if (pages > 0 && pageSize > 0 && !getrlimit(RLIMIT_AS, &lim)) {
        auto budget = memoryBudget(uint64_t(pages) * pageSize);
        lim.rlim_cur = std::min<rlim_t>(lim.rlim_cur, budget);
        setrlimit(RLIMIT_AS, &lim);
    }
    rlimit cores{0,0};
    setrlimit(RLIMIT_CORE, &cores);
#endif
}
} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    ql::CommandLine command(argc, argv);
#endif
    if (argc != 4 && argc != 5) return 2;
    limitResources(argc == 5 ? std::strtoul(argv[4], nullptr, 10) : 0);
    std::string error;
    try {
        auto ext = identify(argv[1]);
        ql::Scene scene;
        if (ql::includes(ql::swFormats, ext)) scene = ql::importSolidWorks(argv[1], ext);
        else if (ql::includes(ql::cadFormats, ext)) scene = ql::importCad(argv[1], ext, std::string_view(argv[3]) == "fine");
        else scene = ql::importMesh(argv[1], ext);
        ql::saveScene(argv[2], scene);
        return 0;
    } catch (const std::bad_alloc&) {
        error = "解析模型所需内存过大，请尝试普通精度或分拆装配。";
    } catch (const std::exception& e) {
        error = e.what();
    } catch (...) {
        error = "几何解析失败，请检查文件是否完整。";
    }
    std::ofstream out(std::filesystem::u8path(argv[2]), std::ios::binary | std::ios::trunc);
    out.write("QL3DERR", 8);
    out << error.substr(0,4096);
    return 1;
}
