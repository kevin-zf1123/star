#import <AppKit/AppKit.h>
// QPageSetupDialog::exec uses NSModalPanelRunLoopMode, which does not dispatch
// the offscreen Qt event timers. Cancel the real panel in its native loop.
void schedule_native_print_cancel(){
    CFRunLoopTimerRef timer=CFRunLoopTimerCreateWithHandler(kCFAllocatorDefault,CFAbsoluteTimeGetCurrent()+0.05,0.05,0,0,^(CFRunLoopTimerRef active){
        if([NSApp modalWindow]){[NSApp abortModal];CFRunLoopTimerInvalidate(active);}
    });
    CFRunLoopAddTimer(CFRunLoopGetCurrent(),timer,(__bridge CFStringRef)NSModalPanelRunLoopMode);CFRelease(timer);
}
