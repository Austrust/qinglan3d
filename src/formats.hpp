#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>

namespace ql {
inline constexpr std::string_view swFormats[] = {"sldprt", "sldasm"};
inline constexpr std::string_view cadFormats[] = {
    "step", "stp", "stepz", "stpz", "igs", "iges", "brep", "brp", "fcstd"
};
inline constexpr std::string_view meshFormats[] = {
    "stl", "obj", "ply", "3mf", "glb", "gltf", "dae", "fbx", "3ds", "off", "dxf", "x3d"
};

inline std::string suffix(const std::string& path) {
    auto s = std::filesystem::u8path(path).extension().u8string();
    if (!s.empty()) s.erase(0, 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

template<size_t N>
bool includes(const std::string_view (&formats)[N], std::string_view ext) {
    return std::find(std::begin(formats), std::end(formats), ext) != std::end(formats);
}
} // namespace ql
