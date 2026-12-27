#include "app.hpp"
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CALayer.h>
extern "C" {
#include <gdk/quartz/gdkquartz-cocoa-access.h>
}
#include <iostream>
#include <stdexcept>

namespace ql {
namespace {
// GTK 3 Quartz presents the window through a layer backed by Cairo. Attaching
// a second GL drawable to that NSView can suppress its updateLayer callbacks.
// Keep GL off the view and let GTK composite the model, HUD and controls.
struct Canvas {
    NSOpenGLContext* context = nil;
    GLuint target = 0, color = 0;
    cairo_surface_t* image = nullptr;
    bool dirty = true;
    guint pending = 0;

    void cancelRefresh() {
        if (pending) {g_source_remove(pending);pending=0;}
    }

    void begin(int width,int height) {
        if (!context) {
            NSOpenGLPixelFormatAttribute attributes[] = {
                NSOpenGLPFAOpenGLProfile,NSOpenGLProfileVersion3_2Core,
                NSOpenGLPFAColorSize,24,NSOpenGLPFAAlphaSize,8,0
            };
            auto* format=[[NSOpenGLPixelFormat alloc] initWithAttributes:attributes];
            if (format) context=[[NSOpenGLContext alloc] initWithFormat:format shareContext:nil];
            [format release];
            if (!context) throw std::runtime_error(Renderer::driverHelp());
        }
        [context makeCurrentContext];
        if (!target) {
            glGenFramebuffers(1,&target);
            glGenRenderbuffers(1,&color);
        }
        glBindFramebuffer(GL_FRAMEBUFFER,target);
        if (image && cairo_image_surface_get_width(image)==width && cairo_image_surface_get_height(image)==height)
            return;
        glBindRenderbuffer(GL_RENDERBUFFER,color);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,width,height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("无法创建视口缓冲区，请尝试减小窗口。");
        if (image) cairo_surface_destroy(image);
        image=cairo_image_surface_create(CAIRO_FORMAT_RGB24,width,height);
        if (cairo_surface_status(image)!=CAIRO_STATUS_SUCCESS)
            throw std::runtime_error("无法为视口分配内存。");
    }

    void update() {
        // Read directly into the reusable native-endian surface. Flip the
        // drawing coordinates instead of allocating and copying another frame.
        cairo_surface_flush(image);
        glPixelStorei(GL_PACK_ALIGNMENT,4);
        glReadPixels(0,0,cairo_image_surface_get_width(image),cairo_image_surface_get_height(image),
                     GL_BGRA,GL_UNSIGNED_INT_8_8_8_8_REV,cairo_image_surface_get_data(image));
        cairo_surface_mark_dirty(image);
        dirty=false;
    }

    void paint(cairo_t* cr,int scale) {
        cairo_save(cr);
        cairo_scale(cr,1./scale,-1./scale);
        cairo_set_source_surface(cr,image,0,-cairo_image_surface_get_height(image));
        cairo_paint(cr);
        cairo_restore(cr);
    }

    void release(Renderer& renderer) {
        cancelRefresh();
        if (context) {
            [context makeCurrentContext];
            renderer.release();
            glDeleteFramebuffers(1,&target);
            glDeleteRenderbuffers(1,&color);
            [NSOpenGLContext clearCurrentContext];
            [context release];
        }
        if (image) cairo_surface_destroy(image);
        *this=Canvas{};
    }
};

Canvas* canvas(GtkWidget* widget) {
    return static_cast<Canvas*>(g_object_get_data(G_OBJECT(widget),"ql-canvas"));
}
} // namespace

void App::connectQuartz() {
    g_object_set_data_full(G_OBJECT(gl),"ql-canvas",new Canvas,+[](gpointer p){delete static_cast<Canvas*>(p);});
    ui::on(gl,"unrealize",[this]{canvas(gl)->release(renderer);});
    auto draw=+[](GtkWidget* widget,cairo_t* cr,App* app)->gboolean {
        if (!app->ready || app->failed) return FALSE;
        auto* frame=canvas(widget);
        frame->cancelRefresh();
        const int scale=gtk_widget_get_scale_factor(widget);
        if (frame->dirty) {
            @autoreleasepool {
                try {
                    frame->begin(gtk_widget_get_allocated_width(widget)*scale,
                                 gtk_widget_get_allocated_height(widget)*scale);
                    app->render();
                    if (!app->failed) frame->update();
                } catch (const std::exception& ex) {
                    app->renderError(ex.what());
                }
                [NSOpenGLContext clearCurrentContext];
            }
        }
        if (!app->failed && frame->image) frame->paint(cr,scale);
        return TRUE;
    };
    g_signal_connect(gl,"draw",G_CALLBACK(draw),this);
}

void App::queueQuartz() {
    auto* frame=canvas(gl);
    frame->dirty=true;
    gtk_widget_queue_draw(gl);
    // A virtual display can stop delivering display-link callbacks after a
    // frame. Only wake the window if GTK has not painted within two refreshes.
    if (failed || frame->pending || !gtk_widget_get_mapped(gl)) return;
    frame->pending=g_timeout_add(40,+[](gpointer data)->gboolean {
        auto* app=static_cast<App*>(data);
        auto* frame=canvas(app->gl);
        if (app->ready && frame->dirty && gtk_widget_get_mapped(app->gl)) {
            @autoreleasepool {
                gtk_container_check_resize(GTK_CONTAINER(app->window));
                NSView* view=gdk_quartz_window_get_nsview(gtk_widget_get_window(app->window));
                [view setNeedsDisplay:YES];
                [view displayIfNeeded];
                [[view layer] displayIfNeeded];
                if (app->opt.trace && app->firstFrame) std::cerr<<"waiting_for_window_redraw=1\n";
            }
        }
        frame->pending=0;
        return G_SOURCE_REMOVE;
    },this);
}

void App::renderError(const char* reason) {
    failed=true;
    if (!opt.snapshot.empty()) { message("绘制失败",reason,true);return; }
    std::cerr<<reason<<'\n';
    g_object_set_data_full(G_OBJECT(gl),"ql-render-error",g_strdup(reason),g_free);
    g_idle_add(+[](gpointer data)->gboolean {
        auto* app=static_cast<App*>(data);
        if (app->ready) app->message("绘制失败",static_cast<const char*>(
            g_object_get_data(G_OBJECT(app->gl),"ql-render-error")),true);
        return G_SOURCE_REMOVE;
    },this);
}
} // namespace ql
