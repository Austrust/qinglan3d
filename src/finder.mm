#include "app.hpp"
#import <Cocoa/Cocoa.h>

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
