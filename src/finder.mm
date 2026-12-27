#include "app.hpp"
#import <Cocoa/Cocoa.h>
#include <iostream>

// gtk_init creates NSApp, but unlike GtkApplication it does not install a
// delegate or finish launching. AppKit queues Finder requests until then.
@interface QLDocumentHandler : NSObject <NSApplicationDelegate> {
    ql::App* viewer;
    BOOL launched;
}
- (instancetype)initWithViewer:(ql::App*)app;
@end

@implementation QLDocumentHandler
- (instancetype)initWithViewer:(ql::App*)app {
    self=[super init];
    if (self) viewer=app;
    return self;
}
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    launched=YES;
}
- (void)application:(NSApplication*)sender openFiles:(NSArray<NSString*>*)paths {
    const char* name=[[paths firstObject] fileSystemRepresentation];
    if (name && !launched) viewer->openFile(name);
    else if (name) {
        // AppKit also dispatches Apple events from inside GDK's poll function.
        // Return to GLib before presenting the GTK window or starting a GTask.
        struct Request { ql::App* app; std::string path; };
        g_idle_add_full(G_PRIORITY_DEFAULT,+[](gpointer p)->gboolean {
            auto* request=static_cast<Request*>(p);
            request->app->openFile(std::move(request->path));
            return G_SOURCE_REMOVE;
        },new Request{viewer,name},+[](gpointer p){delete static_cast<Request*>(p);});
    }
    [sender replyToOpenOrPrint:name ? NSApplicationDelegateReplySuccess : NSApplicationDelegateReplyFailure];
}
@end

void ql::App::listenForDocuments() {
    @autoreleasepool {
        if (opt.trace) std::cerr<<"viewer_pid="<<[[NSProcessInfo processInfo] processIdentifier]<<'\n';
        static QLDocumentHandler* handler=[[QLDocumentHandler alloc] initWithViewer:this];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp setDelegate:handler];
        // App::openFile retains an initial path until the GTK window exists.
        [NSApp finishLaunching];
        [NSApp activate];
    }
}
