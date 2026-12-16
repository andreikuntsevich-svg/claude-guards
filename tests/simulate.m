// Compile the actual guard in a separate test executable. Simulate OS callbacks
// inside this process only. Neither macOS nor other sessions see these events.
#import <AppKit/AppKit.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
static bool simulatedLid, otherNetwork;
#define CG_FAKE_UPLINKS
#define IORegistryEntryCreateCFProperty(a,b,c,d) CFBridgingRetain(@(simulatedLid))
#define main guardMain
#include "../guard.m"
#undef main

// One Wi-Fi link. Its router is 02:00:5e:00:00:01, or 02:00:5e:00:00:02 after offnet.
static int systemUplinks(CGUplink *out, int max) {
    if (max < 1) return 0;
    memset(out, 0, sizeof *out);
    snprintf(out->name, sizeof out->name, "en0");
    snprintf(out->gateway, sizeof out->gateway, "192.0.2.1");
    memcpy(out->mac, otherNetwork ? "\x02\x00\x5e\x00\x00\x02" : "\x02\x00\x5e\x00\x00\x01", 6);
    out->known = true;
    return 1;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc > 1 && !strcmp(argv[1], "--record")) return guardMain(argc, argv);
        NSString *file = NSProcessInfo.processInfo.environment[@"TEST_EVENT"];
        if (!file) return 1;
        [NSTimer scheduledTimerWithTimeInterval:0.03 repeats:YES block:^(NSTimer *timer) {
            (void)timer;
            NSString *event = [NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding
                                                           error:NULL];
            if (!event.length) return;
            NSNotificationCenter *ws = NSWorkspace.sharedWorkspace.notificationCenter;
            if ([event isEqual:@"sleep"]) [ws postNotificationName:NSWorkspaceWillSleepNotification object:nil];
            if ([event isEqual:@"wake"]) [ws postNotificationName:NSWorkspaceDidWakeNotification object:nil];
            if ([event isEqual:@"lock"]) screenEvent(true);
            if ([event isEqual:@"unlock"]) screenEvent(false);
            if ([event isEqual:@"close"]) simulatedLid = true;
            if ([event isEqual:@"open"]) simulatedLid = false;
            if ([event isEqual:@"display-off"]) [ws postNotificationName:NSWorkspaceScreensDidSleepNotification object:nil];
            if ([event isEqual:@"offnet"]) otherNetwork = true;
            if ([event isEqual:@"onnet"]) otherNetwork = false;
            if ([event isEqual:@"display-on"]) [ws postNotificationName:NSWorkspaceScreensDidWakeNotification object:nil];
            unlink(file.fileSystemRepresentation);
        }];
        return guardMain(argc, argv);
    }
}
