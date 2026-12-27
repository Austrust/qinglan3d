#include "app.hpp"
#import <Cocoa/Cocoa.h>
#include <iostream>

// gtk_init creates NSApp, but unlike GtkApplication it does not install a
// delegate or finish launching. AppKit queues Finder requests until then.
@interface QLDocumentHandler : NSObject <NSApplicationDelegate> {
    ql::App* viewer;
}
- (instancetype)initWithViewer:(ql::App*)app;
@end

@implementation QLDocumentHandler
- (instancetype)initWithViewer:(ql::App*)app {
    self=[super init];
    if (self) viewer=app;
    return self;
}
- (void)application:(NSApplication*)sender openFiles:(NSArray<NSString*>*)paths {
    const char* name=[[paths firstObject] fileSystemRepresentation];
    if (name) viewer->openFile(name);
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
