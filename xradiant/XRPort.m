//
//  XRPort.m
//  XRadiantPort glue: installs hooks, routes H5 rpc responses to the XR runtime,
//  and schedules the cloud script run (AntOrchard.js / 芭芭农场).
//

#import "XRPort.h"
#import "XRJSEngine.h"
#import "XRH5Bridge.h"
#import "XRCloudClient.h"
#import "AntForestManager.h"
#import <UIKit/UIKit.h>

static BOOL gXRInstalled = NO;
static BOOL gXRFirstRunScheduled = NO;
static BOOL gXRRunning = NO;
static dispatch_source_t gXRTimer = nil;
static NSString *gXRLastRunSummary = nil;
static NSString *gXRLastRunLogTail = nil;

static void XRPortRecordStage(NSString *msg) {
    if (!msg.length) return;
    AntForestManager *m = [AntForestManager sharedInstance];
    if ([m respondsToSelector:@selector(recordStage:)]) {
        [m recordStage:msg];
    }
}

static void XRPortRunCloudFarmScriptIfNeeded(BOOL manual) {
    if (!manual && ![XRJSEngine cloudScriptsEnabled]) return;
    if (gXRRunning) { NSLog(@"[XRPort] AntOrchard 正在运行，跳过本次触发"); return; }
    AntForestManager *m = [AntForestManager sharedInstance];
    if (m.jsBridge == nil) { NSLog(@"[XRPort] AntOrchard 跳过：jsBridge 未就绪（还没打开森林首页）"); return; }
    gXRRunning = YES;
    NSLog(@"[XRPort] AntOrchard (芭芭农场) run start");
    XRPortRecordStage(@"XRadiant 芭芭农场脚本开始执行");
    [[XRJSEngine sharedEngine] runAntOrchardWithCompletion:^(BOOL ok, NSString * _Nullable err, NSString * _Nullable log) {
        gXRRunning = NO;
        NSString *tail = log.length > 250 ? [log substringFromIndex:log.length - 250] : (log ?: @"");
        gXRLastRunLogTail = tail;
        NSDateFormatter *f = [[NSDateFormatter alloc] init];
        f.dateFormat = @"HH:mm:ss";
        NSString *when = [f stringFromDate:[NSDate date]];
        if (ok) {
            gXRLastRunSummary = [NSString stringWithFormat:@"上次运行 %@ 完成", when];
            NSLog(@"[XRPort] AntOrchard done ok=1\n%@", tail);
            XRPortRecordStage([NSString stringWithFormat:@"XRadiant 芭芭农场脚本执行完成（%@）", when]);
        } else {
            gXRLastRunSummary = [NSString stringWithFormat:@"上次运行 %@ 出错: %@", when, err ?: @"?"];
            NSLog(@"[XRPort] AntOrchard FAILED: %@\n%@", err, tail);
            XRPortRecordStage([NSString stringWithFormat:@"XRadiant 芭芭农场脚本出错: %@", err ?: @"?"]);
        }
    }];
}

void XRPortRunNow(void) {
    XRPortRunCloudFarmScriptIfNeeded(YES);
}

NSString * _Nullable XRPortLastRunSummary(void) {
    return gXRLastRunSummary;
}

NSString * _Nullable XRPortLastRunLogTail(void) {
    return gXRLastRunLogTail;
}

void XRPortInstallIfNeeded(void) {
    if (gXRInstalled) return;
    gXRInstalled = YES;
    NSLog(@"[XRPort] installed (QuickJS bytecode runtime ready)");

    /* Keep the cloud refreshToken chain alive: rotate proactively whenever the app becomes
       active and the last rotation is older than xr.cloud.proactiveHours (default 12h). */
    [[NSNotificationCenter defaultCenter] addObserverForName:UIApplicationDidBecomeActiveNotification
                                                      object:nil
                                                       queue:[NSOperationQueue mainQueue]
                                                  usingBlock:^(__unused NSNotification *note) {
        [[XRCloudClient sharedClient] proactiveRefreshIfDueWithCompletion:nil];
    }];
    [[XRCloudClient sharedClient] proactiveRefreshIfDueWithCompletion:nil];
}

void XRPortHandleResponse(id value) {
    [[XRH5Bridge sharedBridge] handleIncomingResponse:value];

    if (!gXRFirstRunScheduled) {
        AntForestManager *m = [AntForestManager sharedInstance];
        if (m.jsBridge != nil) {
            gXRFirstRunScheduled = YES;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)),
                           dispatch_get_main_queue(), ^{
                XRPortRunCloudFarmScriptIfNeeded(NO);
            });
            if (gXRTimer == nil) {
                dispatch_queue_t q = dispatch_get_main_queue();
                gXRTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, q);
                dispatch_source_set_timer(gXRTimer,
                                          dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1800.0 * NSEC_PER_SEC)),
                                          (uint64_t)(1800.0 * NSEC_PER_SEC),
                                          (uint64_t)(60.0 * NSEC_PER_SEC));
                dispatch_source_set_event_handler(gXRTimer, ^{
                    XRPortRunCloudFarmScriptIfNeeded(NO);
                });
                dispatch_resume(gXRTimer);
            }
        }
    }
}

void XRPortOnBridgeFlush(id bridge, id url) {
    (void)bridge;
    (void)url;
}
