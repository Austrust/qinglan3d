#pragma once

#include "view.hpp"
#include <epoxy/gl.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

namespace ql {
// Calls require a current desktop GL context. GPU memory is shared by all
// occurrences of the same part, including when an assembly is exploded.
class Renderer {
    struct Geometry {
        GLuint vao[2]{}, buf[3]{};
        GLsizei indexCount = 0, lineCount = 0;
    };
    std::vector<Geometry> gpu;
    struct Highlight {
        GLuint vao=0, buffer=0;
        std::weak_ptr<const Feature> source;
    } highlights[3];
    GLuint solid = 0, line = 0, background = 0, cap = 0, depth = 0, empty = 0;
    GLuint samplesFbo = 0, buffers[2]{}, shadowMap = 0, shadowFbo = 0;
    int width = 0, height = 0;
    void init();
    void resize(int w, int h);
    void upload(const Scene& scene);
    void highlightFaces(const View& view);
    void releaseMeshes();
    void releaseBuffer();
public:
#ifdef __APPLE__
    // GDK Quartz creates an NSOpenGLProfileVersion3_2Core context.
    static constexpr int requiredGL = 32;
#else
    static constexpr int requiredGL = 33;
#endif
    static const char* driverHelp();
    bool dirty = true;
    void release();
    void render(const View& view, int scale);
    GdkPixbuf* capture() const;
};
} // namespace ql
