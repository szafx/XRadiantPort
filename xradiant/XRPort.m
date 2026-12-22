//
//  XRPort.m
//  XRadiantPort glue: installs hooks, routes responses, runs a one-shot self-test
//  (CooperatePlantList.js) once the Ant Forest H5 bridge is bound.
//

#import "XRPort.h"
#import "XRJSEngine.h"
#import "XRH5Bridge.h"
#import "XRTestScript.h"
#import "AntForestManager.h"
#import <UIKit/UIKit.h>

static BOOL gXRInstalled = NO;
static BOOL gXRTestStarted = NO;

static UIViewController *XRTopViewController(void) {
    UIWindow *w = nil;
    for (UIWindow *win in UIApplication.sharedApplication.windows) {
        if (win.isKeyWindow) { w = win; break; }
    }
    if (!w) w = UIApplication.sharedApplication.windows.firstObject;
    UIViewController *vc = w.rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    return vc;
}

static void XRPortShowAlert(NSString *title, NSString *msg) {
    dispatch_async(dispatch_get_main_queue(), ^{
        UIViewController *vc = XRTopViewController();
        if (!vc) return;
        UIAlertController *ac = [UIAlertController alertControllerWithTitle:title
                                                                   message:msg
                                                            preferredStyle:UIAlertControllerStyleAlert];
        [ac addAction:[UIAlertAction actionWithTitle:@"确定" style:UIAlertActionStyleDefault handler:nil]];
        [vc presentViewController:ac animated:YES completion:nil];
    });
}

static void XRPortRunSelfTest(void) {
    NSData *bc = [NSData dataWithBytes:kXRTestScript length:kXRTestScriptLen];
    NSLog(@"[XRPort] self-test start: CooperatePlantList (%lu bytes)", (unsigned long)bc.length);
    [[XRJSEngine sharedEngine] runBytecode:bc
                                  fileName:@"CooperatePlantList.js"
                               displayName:@"合种列表"
                                       tag:@"合种列表"
                                completion:^(BOOL ok, NSString *err, NSString *log) {
        NSString *tail = log.length > 700 ? [log substringFromIndex:log.length - 700] : log;
        NSString *msg = ok ? [NSString stringWithFormat:@"OK\n%@", tail]
                           : [NSString stringWithFormat:@"FAIL: %@\n%@", err, tail];
        NSLog(@"[XRPort] self-test done ok=%d err=%@\n%@", ok, err, log);
        XRPortShowAlert(@"XRadiantPort 自测", msg);
    }];
}

void XRPortInstallIfNeeded(void) {
    if (gXRInstalled) return;
    gXRInstalled = YES;
    NSLog(@"[XRPort] installed (QuickJS bytecode runtime ready)");
}

void XRPortHandleResponse(id value) {
    [[XRH5Bridge sharedBridge] handleIncomingResponse:value];

    if (!gXRTestStarted) {
        AntForestManager *m = [AntForestManager sharedInstance];
        if (m.jsBridge != nil) {
            gXRTestStarted = YES;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)),
                           dispatch_get_main_queue(), ^{
                XRPortRunSelfTest();
            });
        }
    }
}

void XRPortOnBridgeFlush(id bridge, id url) {
    (void)bridge;
    (void)url;
}
