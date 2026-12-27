#pragma once

#ifdef _WIN32
#include <glib.h>
#include <glib/gwin32.h>
#include <memory>

namespace ql {
// CRT argv is encoded in the current Windows code page. Both the viewer and
// its helper need lossless UTF-8 even when the desktop uses another locale.
struct CommandLine {
    std::unique_ptr<gchar*, decltype(&g_strfreev)> strings{g_win32_get_command_line(), &g_strfreev};
    CommandLine(int& argc, char**& argv) {
        argv = strings.get();
        argc = int(g_strv_length(argv));
    }
};
} // namespace ql
#endif
