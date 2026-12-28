#pragma once

#include "io.hpp"
#include <gio/gio.h>

namespace ql {
#ifdef QL_PREVIEW
inline constexpr char profile[]="qinglan3d-preview";
inline constexpr char appTitle[]="轻览 3D · 界面预览";
#else
inline constexpr char profile[]="qinglan3d";
inline constexpr char appTitle[]="轻览 3D";
#endif
std::string binDir();
std::string asset(const std::string& file);
std::string utf8(const std::string& s);
Document loadDocument(const std::string& path, bool fine, bool refresh, GCancellable* cancel);
void clearCache();
} // namespace ql
