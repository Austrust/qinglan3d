#include "app.hpp"
#import <Cocoa/Cocoa.h>
extern "C" {
#include <gdk/quartz/gdkquartz-cocoa-access.h>
}

// GTK runs the Cocoa event loop and owns NSApp's delegate. Handle only the
// Finder's Open Documents event, including one delivered during GTK startup.
@interface QLDocumentHandler : NSObject {
    ql::App* viewer;
    std::string pending;
}
- (void)attach:(ql::App*)app;
- (void)open:(NSAppleEventDescriptor*)event reply:(NSAppleEventDescriptor*)reply;
@end

@implementation QLDocumentHandler
- (void)attach:(ql::App*)app {
    viewer = app;
    if (viewer && !pending.empty()) viewer->openFile(std::move(pending));
}
- (void)open:(NSAppleEventDescriptor*)event reply:(NSAppleEventDescriptor*)reply {
    NSAppleEventDescriptor* items = [event paramDescriptorForKeyword:keyDirectObject];
    NSURL* url = [[items descriptorAtIndex:1] fileURLValue];
    if (![url isFileURL]) return;
    const char* name = [url fileSystemRepresentation];
    if (!name) return;
    if (viewer) viewer->openFile(name);
    else pending = name;
}
@end

void ql::listenForDocuments(App* app) {
    @autoreleasepool {
        static QLDocumentHandler* handler = [QLDocumentHandler new];
        // Direct launches from a terminal also need a foreground application
        // for AppKit to dispatch window events and draw the first frame.
        if (app) {
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            [NSApp activate];
        }
        [handler attach:app];
        [[NSAppleEventManager sharedAppleEventManager] setEventHandler:handler
            andSelector:@selector(open:reply:) forEventClass:kCoreEventClass andEventID:kAEOpenDocuments];
    }
}

void ql::requestDisplay(GtkWidget* window) {
    // Quartz may stop delivering display-link ticks on a virtual screen. Ask
    // AppKit to update the backing layer once after GTK has laid out the UI.
    // Coalesce pointer motion, and let the window own the lifetime of the idle.
    if (!gtk_widget_get_mapped(window) || g_object_get_data(G_OBJECT(window),"ql-display")) return;
    g_object_set_data(G_OBJECT(window),"ql-display",GINT_TO_POINTER(1));
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,+[](gpointer data)->gboolean {
        @autoreleasepool {
            auto* widget=GTK_WIDGET(data);
            if (gtk_widget_get_mapped(widget)) {
                gtk_container_check_resize(GTK_CONTAINER(widget));
                NSView* view=gdk_quartz_window_get_nsview(gtk_widget_get_window(widget));
                [view setNeedsDisplay:YES];
                [view displayIfNeeded];
            }
            g_object_set_data(G_OBJECT(widget),"ql-display",nullptr);
        }
        return G_SOURCE_REMOVE;
    },g_object_ref(window),g_object_unref);
}
