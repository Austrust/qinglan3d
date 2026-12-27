#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <fcntl.h>
#include <locale.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

namespace ql::files {
namespace fs = std::filesystem;

// libarchive converts ZIP names to the current locale while reading the header,
// before archive_entry_pathname_utf8 can retrieve them. Keep the change local.
class ArchiveLocale {
public:
    ArchiveLocale(const ArchiveLocale&) = delete;
    ArchiveLocale& operator=(const ArchiveLocale&) = delete;
#ifdef _WIN32
    ArchiveLocale() {
        const char* name = ::setlocale(LC_CTYPE, nullptr);
        if (!name) return;
        previous = name;
        mode = _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
        if (mode != -1) ::setlocale(LC_CTYPE, ".UTF-8");
    }
    ~ArchiveLocale() {
        if (mode == -1) return;
        ::setlocale(LC_CTYPE, previous.c_str());
        _configthreadlocale(mode);
    }
private:
    int mode = -1;
    std::string previous;
#else
    ArchiveLocale() {
#ifdef __APPLE__
        constexpr auto utf8 = "en_US.UTF-8";
#else
        constexpr auto utf8 = "C.UTF-8";
#endif
        auto current = uselocale(nullptr);
        if (!current) return;
        auto base = duplocale(current);
        if (!base) return;
        active = newlocale(LC_CTYPE_MASK, utf8, base);
        if (active) previous = uselocale(active);
        else freelocale(base);
    }
    ~ArchiveLocale() {
        if (previous) uselocale(previous);
        if (active) freelocale(active);
    }
private:
    locale_t active = nullptr, previous = nullptr;
#endif
};

struct CloseFile {
    void operator()(std::FILE* f) const { std::fclose(f); }
};
struct Input {
    std::unique_ptr<std::FILE, CloseFile> stream;
    size_t size = 0;
};

// Resolve each untrusted component from an open directory, never by checking
// a pathname and then reopening it. Only the user-selected path may follow links.
class FileHandle {
#ifdef _WIN32
    HANDLE value = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION info{};
#else
    int value = -1;
#endif
public:
    FileHandle() = default;
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    FileHandle& operator=(FileHandle&& other) noexcept {
        std::swap(value, other.value);
#ifdef _WIN32
        std::swap(info, other.info);
#endif
        return *this;
    }
#ifdef _WIN32
    explicit operator bool() const { return value != INVALID_HANDLE_VALUE; }
    ~FileHandle() { if (*this) CloseHandle(value); }
    FileHandle(const fs::path& path, bool directory, bool follow, const FileHandle* parent = nullptr) {
        constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
        const DWORD access = directory ? FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE : FILE_GENERIC_READ;
        if (parent) {
            // Win32 path parsing would interpret drive letters and device names.
            // NtOpenFile takes a single literal name relative to RootDirectory.
            const auto& name = path.native();
            if (name.empty() || name.size() > UINT16_MAX / sizeof(wchar_t) ||
                name.back() == L'.' || name.back() == L' ' || name.find_first_of(L"\\/:*?\"<>|") != name.npos) return;
            UNICODE_STRING leaf{};
            leaf.Length = leaf.MaximumLength = static_cast<USHORT>(name.size() * sizeof(wchar_t));
            leaf.Buffer = const_cast<wchar_t*>(name.data());
            OBJECT_ATTRIBUTES attr{};
            attr.Length = sizeof(attr);
            attr.RootDirectory = parent->value;
            attr.ObjectName = &leaf;
            attr.Attributes = OBJ_CASE_INSENSITIVE;
            IO_STATUS_BLOCK status{};
            HANDLE child = INVALID_HANDLE_VALUE;
            const ULONG options = FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT |
                                  (directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE);
            if (NtOpenFile(&child, access, &attr, &status, share, options) < 0) return;
            value = child;
        } else {
            DWORD flags = directory ? FILE_FLAG_BACKUP_SEMANTICS : 0;
            if (!follow) flags |= FILE_FLAG_OPEN_REPARSE_POINT;
            value = CreateFileW(path.c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr);
        }
        if (*this && (GetFileType(value) != FILE_TYPE_DISK || !GetFileInformationByHandle(value, &info) ||
                      bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
                      (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)))) {
            CloseHandle(value);
            value = INVALID_HANDLE_VALUE;
        }
    }
    Input input() {
        Input result;
        if (!*this) return result;
        int fd = _open_osfhandle(reinterpret_cast<intptr_t>(value), _O_RDONLY | _O_BINARY | _O_NOINHERIT);
        if (fd < 0) return result;
        value = INVALID_HANDLE_VALUE; // The CRT now owns the handle.
        result.stream.reset(_fdopen(fd, "rb"));
        if (!result.stream) _close(fd);
        else result.size = (uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        return result;
    }
#else
    explicit operator bool() const { return value >= 0; }
    ~FileHandle() { if (*this) ::close(value); }
    FileHandle(const fs::path& path, bool directory, bool follow, const FileHandle* parent = nullptr) {
        int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
        if (directory) flags |= O_DIRECTORY;
        if (!follow) flags |= O_NOFOLLOW;
        value = ::openat(parent ? parent->value : AT_FDCWD, path.c_str(), flags);
    }
    Input input() {
        Input result;
        struct stat st{};
        if (!*this || ::fstat(value, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return result;
        result.stream.reset(::fdopen(value, "rb"));
        if (result.stream) {
            value = -1;
            result.size = st.st_size;
        }
        return result;
    }
#endif
};

inline Input openModel(const fs::path& path, bool follow = false) {
    return FileHandle(path, false, follow).input();
}

class Directory {
    FileHandle root;
public:
    explicit Directory(const fs::path& path, bool follow = false) : root(path, true, follow) {}
    Input open(const fs::path& relative) const {
        const auto& text = relative.native();
        if (!root || relative.has_root_path() || text.find(':') != text.npos || text.find('\0') != text.npos) return {};
        FileHandle current;
        const FileHandle* parent = &root;
        for (auto it = relative.begin(); it != relative.end(); ++it) {
            if (it->empty() || *it == "..") return {};
            if (*it == ".") continue;
            if (std::next(it) == relative.end()) return FileHandle(*it, false, false, parent).input();
            current = FileHandle(*it, true, false, parent);
            if (!current) return {};
            parent = &current;
        }
        return {};
    }
};
} // namespace ql::files
