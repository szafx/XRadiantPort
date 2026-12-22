//
//  XRCloudLogin.m — hidden WKWebView runner for the Cap captcha widget.
//

#import "XRCloudLogin.h"
#import "XRCloudCapAssets.h"
#import <WebKit/WebKit.h>
#import <UIKit/UIKit.h>

static NSString *XRDecodeB64CString(const char *b64) {
    if (!b64) return @"";
    NSString *s = [NSString stringWithUTF8String:b64];
    NSData *d = [[NSData alloc] initWithBase64EncodedString:(s ?: @"") options:0];
    if (!d) return @"";
    NSString *r = [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding];
    return r ?: @"";
}

@interface XRCloudCapMessageHandler : NSObject <WKScriptMessageHandler>
@property (nonatomic, copy, nullable) void (^onMessage)(NSDictionary *body);
@end

@implementation XRCloudCapMessageHandler
- (void)userContentController:(WKUserContentController *)userContentController didReceiveScriptMessage:(WKScriptMessage *)message {
    if (![message.body isKindOfClass:NSDictionary.class]) return;
    if (self.onMessage) self.onMessage((NSDictionary *)message.body);
}
@end

@interface XRCloudCapRunner : NSObject <WKNavigationDelegate>
@property (nonatomic, strong) WKWebView *webView;
@property (nonatomic, strong) UIWindow *window;
@property (nonatomic, strong) XRCloudCapMessageHandler *handler;
@property (nonatomic, copy) void (^completion)(NSString *token, NSString *err);
@property (nonatomic, copy) NSString *capEndpoint;
@property (nonatomic, assign) BOOL finished;
@end

@implementation XRCloudCapRunner

- (void)runWithEndpoint:(NSString *)endpoint completion:(void (^)(NSString *, NSString *))completion {
    self.capEndpoint = endpoint;
    self.completion = completion;
    dispatch_async(dispatch_get_main_queue(), ^{
        [self start];
    });
}

- (NSString *)pageHTML {
    NSString *cap = XRDecodeB64CString(kXRCapScriptB64);
    NSString *pako = XRDecodeB64CString(kXRCapPakoB64);
    NSMutableString *html = [NSMutableString string];
    [html appendString:@"<!doctype html><html><head><meta charset=\"utf-8\"></head><body>"];
    /* pako as data: URL for old iOS without DecompressionStream (cap widget reads window.CAP_PAKO_URL) */
    [html appendFormat:@"<script>window.CAP_PAKO_URL=\"data:text/javascript;base64,%@\";</script>", pako];
    [html appendFormat:@"<script>%@</script>", cap];
    [html appendString:@"<script>window.__xrCapSolve=function(ep){try{var cap=new Cap({apiEndpoint:ep});"
                         "cap.solve().then(function(r){window.webkit.messageHandlers.xrcap.postMessage({ok:true,token:r.token});})"
                         ".catch(function(e){window.webkit.messageHandlers.xrcap.postMessage({ok:false,err:String(e&&(e.code||e.message)||e)});});}"
                         "catch(e){window.webkit.messageHandlers.xrcap.postMessage({ok:false,err:String(e&&e.message||e)});}};"
                         "</script>"];
    [html appendString:@"</body></html>"];
    return html;
}

- (void)start {
    WKWebViewConfiguration *cfg = [[WKWebViewConfiguration alloc] init];
    WKUserContentController *ucc = [[WKUserContentController alloc] init];
    self.handler = [[XRCloudCapMessageHandler alloc] init];
    __weak XRCloudCapRunner *ws = self;
    self.handler.onMessage = ^(NSDictionary *body) {
        [ws handleMessage:body];
    };
    [ucc addScriptMessageHandler:self.handler name:@"xrcap"];
    cfg.userContentController = ucc;

    WKWebView *wv = [[WKWebView alloc] initWithFrame:CGRectMake(0, 0, 320, 420) configuration:cfg];
    self.webView = wv;
    wv.navigationDelegate = self;

    UIWindow *win = nil;
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes) {
        if ([s isKindOfClass:UIWindowScene.class]) {
            win = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)s];
            break;
        }
    }
    if (!win) win = [[UIWindow alloc] initWithFrame:CGRectMake(-400, -400, 320, 420)];
    win.frame = CGRectMake(-400, -400, 320, 420);
    UIViewController *vc = [[UIViewController alloc] init];
    vc.view = wv;
    win.rootViewController = vc;
    win.hidden = NO;
    self.window = win;

    __weak XRCloudCapRunner *ws2 = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(60.0 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [ws2 finishWithToken:nil error:@"cap 验证超时"];
    });

    [wv loadHTMLString:[self pageHTML] baseURL:nil];
}

- (void)webView:(WKWebView *)webView didFinishNavigation:(WKNavigation *)navigation {
    NSString *ep = [self.capEndpoint stringByReplacingOccurrencesOfString:@"'" withString:@""];
    NSString *js = [NSString stringWithFormat:@"window.__xrCapSolve('%@')", ep ?: @""];
    [webView evaluateJavaScript:js completionHandler:^(id result, NSError *error) {
        if (error) NSLog(@"[XRCloud] cap solve js error: %@", error);
    }];
}

- (void)handleMessage:(NSDictionary *)body {
    if (self.finished) return;
    if ([body[@"ok"] boolValue]) {
        id tok = body[@"token"];
        if ([tok isKindOfClass:NSString.class] && [(NSString *)tok length]) {
            [self finishWithToken:(NSString *)tok error:nil];
            return;
        }
    }
    [self finishWithToken:nil error:[NSString stringWithFormat:@"cap 验证失败: %@", body[@"err"] ?: @"?"]];
}

- (void)finishWithToken:(NSString *)token error:(NSString *)err {
    if (self.finished) return;
    self.finished = YES;
    WKWebView *wv = self.webView;
    self.webView = nil;
    dispatch_async(dispatch_get_main_queue(), ^{
        [wv.configuration.userContentController removeScriptMessageHandlerForName:@"xrcap"];
        if (self.window) {
            self.window.hidden = YES;
            self.window = nil;
        }
        void (^done)(NSString *, NSString *) = self.completion;
        self.completion = nil;
        self.handler = nil;
        if (done) done(token, err);
    });
}

@end

@implementation XRCloudLogin

+ (void)requestCapTokenForEndpoint:(NSString *)capEndpoint
                        completion:(void (^)(NSString * _Nullable, NSString * _Nullable))completion {
    static XRCloudCapRunner *gRunner = nil;
    if (gRunner) {
        if (completion) completion(nil, @"cap 验证正在进行中");
        return;
    }
    gRunner = [[XRCloudCapRunner alloc] init];
    __weak XRCloudCapRunner *weakRunner = gRunner;
    [gRunner runWithEndpoint:capEndpoint completion:^(NSString *token, NSString *err) {
        if (completion) completion(token, err);
        XRCloudCapRunner *r = weakRunner;
        if (r) { r.handler = nil; }
        (void)r;
        gRunner = nil;
    }];
}

@end
