#include "ui/activity.h"
#import <Foundation/Foundation.h>
namespace totems {
void setPerforming(bool on) {
    static id<NSObject> token = nil;                       // called on the main thread only
    if (on == (token != nil)) return;
    if (on) token = [[NSProcessInfo processInfo] beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical reason:@"Playing"];
    else { [[NSProcessInfo processInfo] endActivity:token]; token = nil; }
}
}
