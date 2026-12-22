//
//  XRJSEngine.m
//  XRadiantPort — Objective-C host glue for the portable XRadiant JS runtime (XRQjsHost.c).
//
//  Provides the platform callbacks: H5 rpc bridge, Mtop (h5api.m.taobao.com), generic HTTP,
//  action-config store, key/value persistence, logging, notifications.
//

#import "XRJSEngine.h"
#import "XRH5Bridge.h"
#import "XRQjsHost.h"
#import "XRModules.h"
#import "XRScripts.h"
#import "XRActionDefaults.h"
#import "XRCloudClient.h"
#import "AntForestManager.h"

#import <CommonCrypto/CommonDigest.h>
#import <string.h>

@interface XRJSEngine ()
- (void)appendXRLog:(NSString *)s;
- (void)resetXRLog;
- (NSString *)takeXRLog;
- (nullable NSString *)performMtopApi:(NSString *)api
                                 data:(NSString *)dataStr
                              options:(nullable NSDictionary *)opts
                              attempt:(NSInteger)attempt;
@end

static NSString *const kXRActionOverridesKey = @"xr.actionOverrides";
static NSString *const kXRCloudScriptsKey = @"xr.enableCloudScripts";

static NSString *sXRMtopTk = nil;
static NSString *sXRMtopTkEnc = nil;

/* ------------------------------------------------------------------------- */
/* helpers                                                                   */
/* ------------------------------------------------------------------------- */

static char *XRHostDup(NSString *s) {
    if (!s) return NULL;
    const char *c = s.UTF8String;
    if (!c) return NULL;
    size_t n = strlen(c) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, c, n);
    return p;
}

static NSString *XRURLEncodeQueryComponent(NSString *str) {
    if (!str.length) return @"";
    static NSCharacterSet *allowed = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSMutableCharacterSet *cs = [[NSCharacterSet URLQueryAllowedCharacterSet] mutableCopy];
        [cs removeCharactersInString:@"!*'();:@&=+$,/?%#[]"];
        allowed = [cs copy];
    });
    return [str stringByAddingPercentEncodingWithAllowedCharacters:allowed] ?: str;
}

static NSString *XRMD5Hex(NSString *input) {
    if (!input) return @"";
    NSData *d = [input dataUsingEncoding:NSUTF8StringEncoding];
    if (!d) return @"";
    unsigned char digest[CC_MD5_DIGEST_LENGTH];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    CC_MD5(d.bytes, (CC_LONG)d.length, digest);
#pragma clang diagnostic pop
    NSMutableString *hex = [NSMutableString stringWithCapacity:CC_MD5_DIGEST_LENGTH * 2];
    for (int i = 0; i < CC_MD5_DIGEST_LENGTH; i++) [hex appendFormat:@"%02x", digest[i]];
    return hex;
}

/* ------------------------------------------------------------------------- */
/* host callbacks                                                            */
/* ------------------------------------------------------------------------- */

static char *xrhost_rpc(void *ud, const char *op, const char *requestDataJson) {
    @autoreleasepool {
        (void)ud;
        NSString *opStr = (op && *op) ? [NSString stringWithUTF8String:op] : @"";
        if (!opStr.length) return NULL;
        id rd = @[];
        if (requestDataJson && *requestDataJson) {
            NSData *d = [NSData dataWithBytes:requestDataJson length:strlen(requestDataJson)];
            id obj = [NSJSONSerialization JSONObjectWithData:d options:0 error:nil];
            if ([obj isKindOfClass:NSArray.class]) rd = obj;
            else if ([obj isKindOfClass:NSDictionary.class]) rd = @[obj];
        }
        NSDictionary *resp = [[XRH5Bridge sharedBridge] callRPC:opStr requestData:rd timeout:20.0];
        if (![resp isKindOfClass:NSDictionary.class]) return NULL;
        NSData *jd = [NSJSONSerialization dataWithJSONObject:resp options:0 error:nil];
        if (!jd) return NULL;
        NSString *s = [[NSString alloc] initWithData:jd encoding:NSUTF8StringEncoding];
        return XRHostDup(s);
    }
}

static char *xrhost_mtop(void *ud, const char *api, const char *dataText, int usePost,
                         const char *optionsText, long delayMs) {
    (void)delayMs; (void)usePost;
    XRJSEngine *eng = (__bridge XRJSEngine *)ud;
    if (!api || !*api) return NULL;
    @autoreleasepool {
        NSString *apiStr = [NSString stringWithUTF8String:api];
        NSString *dataStr = (dataText && *dataText) ? [NSString stringWithUTF8String:dataText] : @"{}";
        if (!dataStr.length) dataStr = @"{}";
        NSDictionary *opts = nil;
        if (optionsText && *optionsText) {
            NSData *od = [NSData dataWithBytes:optionsText length:strlen(optionsText)];
            id obj = [NSJSONSerialization JSONObjectWithData:od options:0 error:nil];
            if ([obj isKindOfClass:NSDictionary.class]) opts = obj;
        }
        NSString *out = [eng performMtopApi:apiStr data:dataStr options:opts attempt:0];
        return XRHostDup(out);
    }
}

static char *xrhost_http(void *ud, const char *method, const char *url, const char *body,
                         const char *headersJson, long *outStatus,
                         char **outHeadersJson, char **outSetCookiesJson) {
    (void)ud;
    if (!url || !*url) return NULL;
    @autoreleasepool {
        NSString *mStr = (method && *method) ? [[NSString stringWithUTF8String:method] uppercaseString] : @"GET";
        NSString *uStr = [NSString stringWithUTF8String:url];
        NSURL *URL = [NSURL URLWithString:uStr];
        if (!URL) return NULL;
        NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:URL
                                                            cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                        timeoutInterval:15.0];
        req.HTTPMethod = mStr;
        if (body && *body) {
            req.HTTPBody = [NSData dataWithBytes:body length:strlen(body)];
        }
        NSDictionary *hdrs = nil;
        if (headersJson && *headersJson) {
            NSData *hd = [NSData dataWithBytes:headersJson length:strlen(headersJson)];
            id obj = [NSJSONSerialization JSONObjectWithData:hd options:0 error:nil];
            if ([obj isKindOfClass:NSDictionary.class]) hdrs = obj;
        }
        BOOL hasCT = NO;
        if (hdrs) {
            for (id k in hdrs) {
                id v = hdrs[k];
                if ([k isKindOfClass:NSString.class] && [v isKindOfClass:NSString.class]) {
                    if ([[(NSString *)k lowercaseString] isEqualToString:@"content-type"]) hasCT = YES;
                    [req setValue:v forHTTPHeaderField:k];
                }
            }
        }
        if (!hasCT && req.HTTPBody.length) {
            [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        }
        __block NSData *respData = nil;
        __block NSHTTPURLResponse *resp = nil;
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        NSURLSessionDataTask *task = [[NSURLSession sharedSession] dataTaskWithRequest:req
            completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
                respData = data;
                if ([response isKindOfClass:NSHTTPURLResponse.class]) resp = (NSHTTPURLResponse *)response;
                dispatch_semaphore_signal(sem);
            }];
        [task resume];
        if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(18.0 * NSEC_PER_SEC))) != 0) {
            [task cancel];
            return NULL;
        }
        if (outStatus) *outStatus = resp ? (long)resp.statusCode : 0;
        if (outHeadersJson && resp) {
            NSData *hd = [NSJSONSerialization dataWithJSONObject:resp.allHeaderFields ?: @{} options:0 error:nil];
            if (hd) {
                NSString *s = [[NSString alloc] initWithData:hd encoding:NSUTF8StringEncoding];
                *outHeadersJson = (char *)malloc(strlen(s.UTF8String) + 1);
                if (*outHeadersJson) strcpy(*outHeadersJson, s.UTF8String);
            }
        }
        if (outSetCookiesJson && resp) {
            NSArray<NSHTTPCookie *> *cookies = [NSHTTPCookie cookiesWithResponseHeaderFields:resp.allHeaderFields forURL:URL];
            NSMutableArray *arr = [NSMutableArray array];
            for (NSHTTPCookie *c in cookies) [arr addObject:[NSString stringWithFormat:@"%@=%@", c.name, c.value]];
            NSData *cd = [NSJSONSerialization dataWithJSONObject:arr options:0 error:nil];
            if (cd) {
                NSString *s = [[NSString alloc] initWithData:cd encoding:NSUTF8StringEncoding];
                *outSetCookiesJson = (char *)malloc(strlen(s.UTF8String) + 1);
                if (*outSetCookiesJson) strcpy(*outSetCookiesJson, s.UTF8String);
            }
        }
        if (!respData.length) return NULL;
        NSString *s = [[NSString alloc] initWithData:respData encoding:NSUTF8StringEncoding];
        if (!s) s = [[NSString alloc] initWithData:respData encoding:NSISOLatin1StringEncoding];
        return XRHostDup(s);
    }
}

static char *xrhost_config_get(void *ud, long aid) {
    (void)ud;
    @autoreleasepool {
        NSString *v = [XRJSEngine actionValueForId:aid];
        return XRHostDup(v);
    }
}

static void xrhost_config_set(void *ud, long aid, const char *value) {
    (void)ud;
    @autoreleasepool {
        NSString *s = (value && *value) ? [NSString stringWithUTF8String:value] : @"";
        [XRJSEngine setActionValue:s forId:aid];
    }
}

static NSString *XRKVDefaultsKey(const char *ns) {
    return [NSString stringWithFormat:@"xr.kv.%s", ns ? ns : ""];
}

static char *xrhost_kv_get(void *ud, const char *ns, const char *key) {
    (void)ud;
    if (!key) return NULL;
    NSDictionary *map = [[NSUserDefaults standardUserDefaults] dictionaryForKey:XRKVDefaultsKey(ns)];
    if (![map isKindOfClass:NSDictionary.class]) return NULL;
    id v = map[[NSString stringWithUTF8String:key]];
    if (![v isKindOfClass:NSString.class]) return NULL;
    return XRHostDup((NSString *)v);
}

static void xrhost_kv_set(void *ud, const char *ns, const char *key, const char *value) {
    (void)ud;
    if (!key) return;
    @synchronized ([XRJSEngine class]) {
        NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
        NSString *dk = XRKVDefaultsKey(ns);
        NSDictionary *map = [d dictionaryForKey:dk];
        NSMutableDictionary *m = [map isKindOfClass:NSDictionary.class] ? [map mutableCopy] : [NSMutableDictionary dictionary];
        m[[NSString stringWithUTF8String:key]] = (value && *value) ? [NSString stringWithUTF8String:value] : @"";
        [d setObject:[m copy] forKey:dk];
    }
}

static void xrhost_log(void *ud, const char *line) {
    NSString *s = (line && *line) ? [NSString stringWithUTF8String:line] : @"";
    NSLog(@"[XRPort][JS] %@", s);
    XRJSEngine *e = (__bridge XRJSEngine *)ud;
    [e appendXRLog:s];
}

static void xrhost_notify(void *ud, const char *text, const char *url) {
    (void)ud;
    NSLog(@"[XRPort][notify] %s %s", text ? text : "", url ? url : "");
}

static char *xrhost_friend_name(void *ud, const char *userId) {
    (void)ud;
    if (!userId || !*userId) return NULL;
    @autoreleasepool {
        AntForestManager *m = [AntForestManager sharedInstance];
        id c = m.friendsName[[NSString stringWithUTF8String:userId]];
        if (![c isKindOfClass:NSDictionary.class]) return NULL;
        NSString *name = [AntForestManager extractNameFromDictionary:(NSDictionary *)c];
        return XRHostDup(name);
    }
}

static char *xrhost_auth_code(void *ud, const char *appId) {
    (void)ud; (void)appId;
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* XRJSEngine                                                                */
/* ------------------------------------------------------------------------- */

@implementation XRJSEngine {
    dispatch_queue_t _queue;
    NSMutableString *_logBuf;
    NSLock *_logLock;
}

+ (instancetype)sharedEngine {
    static XRJSEngine *inst = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        inst = [[XRJSEngine alloc] init];
    });
    return inst;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _queue = dispatch_queue_create("xradiant.js.engine", DISPATCH_QUEUE_SERIAL);
        _logBuf = [NSMutableString string];
        _logLock = [[NSLock alloc] init];
    }
    return self;
}

/* ---- action config ---- */

+ (nullable NSString *)actionValueForId:(long)actionId {
    NSDictionary *ov = [[NSUserDefaults standardUserDefaults] dictionaryForKey:kXRActionOverridesKey];
    if ([ov isKindOfClass:NSDictionary.class]) {
        id v = ov[[NSString stringWithFormat:@"%ld", actionId]];
        if ([v isKindOfClass:NSString.class]) return (NSString *)v;
    }
    /* effective default tweak: 施肥次数 (50002) server default "0" disables the farm loop;
       XRadiant's UI effectively runs with 200. */
    if (actionId == 50002) return @"200";
    for (size_t i = 0; i < kXRActionDefaultsCount; i++) {
        if (kXRActionDefaults[i].id == actionId) {
            return [NSString stringWithUTF8String:kXRActionDefaults[i].value];
        }
    }
    return nil;
}

+ (void)setActionValue:(nullable NSString *)value forId:(long)actionId {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    NSDictionary *ov = [d dictionaryForKey:kXRActionOverridesKey];
    NSMutableDictionary *m = [ov isKindOfClass:NSDictionary.class] ? [ov mutableCopy] : [NSMutableDictionary dictionary];
    NSString *k = [NSString stringWithFormat:@"%ld", actionId];
    if (value == nil) [m removeObjectForKey:k];
    else m[k] = value;
    [d setObject:[m copy] forKey:kXRActionOverridesKey];
}

+ (BOOL)cloudScriptsEnabled {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    if ([d objectForKey:kXRCloudScriptsKey] == nil) return YES;
    return [d boolForKey:kXRCloudScriptsKey];
}

+ (void)setCloudScriptsEnabled:(BOOL)enabled {
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:kXRCloudScriptsKey];
}

/* ---- logging buffer ---- */

- (void)appendXRLog:(NSString *)s {
    if (!s) return;
    [_logLock lock];
    if (_logBuf.length > 200000) {
        [_logBuf deleteCharactersInRange:NSMakeRange(0, _logBuf.length - 100000)];
    }
    [_logBuf appendString:s];
    [_logBuf appendString:@"\n"];
    [_logLock unlock];
}

- (void)resetXRLog {
    [_logLock lock];
    [_logBuf setString:@""];
    [_logLock unlock];
}

- (NSString *)takeXRLog {
    [_logLock lock];
    NSString *s = [_logBuf copy];
    [_logLock unlock];
    return s;
}

/* ---- mtop (h5api.m.taobao.com, same scheme as the host plugin's mtop calls) ---- */

- (nullable NSString *)performMtopApi:(NSString *)api
                                 data:(NSString *)dataStr
                              options:(nullable NSDictionary *)opts
                              attempt:(NSInteger)attempt {
    NSString *apiVersion = @"1.0";
    if ([opts isKindOfClass:NSDictionary.class]) {
        id v = opts[@"apiVersion"];
        if ([v isKindOfClass:NSString.class] && [(NSString *)v length]) apiVersion = v;
        else if ([v isKindOfClass:NSNumber.class]) apiVersion = [(NSNumber *)v stringValue];
    }
    NSString *tk = sXRMtopTk;
    NSString *tkEnc = sXRMtopTkEnc;
    NSString *token = @"";
    if (tk.length) {
        NSRange u = [tk rangeOfString:@"_"];
        token = (u.location != NSNotFound) ? [tk substringToIndex:u.location] : tk;
    }
    long long ms = (long long)([[NSDate date] timeIntervalSince1970] * 1000.0);
    NSString *tStr = [NSString stringWithFormat:@"%lld", ms];
    NSString *appKey = @"12574478";
    NSString *signRaw = [NSString stringWithFormat:@"%@&%@&%@&%@", token, tStr, appKey, dataStr];
    NSString *sign = XRMD5Hex(signRaw);
    NSString *urlStr = [NSString stringWithFormat:
        @"https://h5api.m.taobao.com/h5/%@/%@/?jsv=2.7.2&appKey=%@&t=%@&sign=%@&api=%@&v=1.0&type=originaljson&dataType=json&data=%@",
        api, apiVersion, appKey, tStr, sign, api, XRURLEncodeQueryComponent(dataStr)];
    NSURL *u = [NSURL URLWithString:urlStr];
    if (!u) return nil;

    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:u
                                                        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                    timeoutInterval:12.0];
    req.HTTPMethod = @"GET";
    req.HTTPShouldHandleCookies = NO;
    [req setValue:@"application/json" forHTTPHeaderField:@"Accept"];
    NSString *referer = nil;
    if ([opts isKindOfClass:NSDictionary.class]) {
        id h = opts[@"headers"];
        if ([h isKindOfClass:NSDictionary.class]) {
            id r = h[@"Referer"] ?: h[@"referer"];
            if ([r isKindOfClass:NSString.class]) referer = r;
        }
        if (!referer.length) {
            id r2 = opts[@"referer"];
            if ([r2 isKindOfClass:NSString.class]) referer = r2;
        }
    }
    if (referer.length) [req setValue:referer forHTTPHeaderField:@"Referer"];
    [req setValue:@"Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Mobile/15E148 AliApp(TB/10.68.10)" forHTTPHeaderField:@"User-Agent"];
    if (tk.length) {
        NSString *cookie = tkEnc.length
            ? [NSString stringWithFormat:@"_m_h5_tk=%@; _m_h5_tk_enc=%@", tk, tkEnc]
            : [NSString stringWithFormat:@"_m_h5_tk=%@", tk];
        [req setValue:cookie forHTTPHeaderField:@"Cookie"];
    }

    __block NSData *respData = nil;
    __block NSHTTPURLResponse *resp = nil;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    NSURLSessionDataTask *task = [[NSURLSession sharedSession] dataTaskWithRequest:req
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            respData = data;
            if ([response isKindOfClass:NSHTTPURLResponse.class]) resp = (NSHTTPURLResponse *)response;
            dispatch_semaphore_signal(sem);
        }];
    [task resume];
    if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(15.0 * NSEC_PER_SEC))) != 0) {
        [task cancel];
        return nil;
    }
    if (!respData.length) return nil;

    if (resp) {
        NSArray<NSHTTPCookie *> *cookies = [NSHTTPCookie cookiesWithResponseHeaderFields:resp.allHeaderFields forURL:u];
        for (NSHTTPCookie *c in cookies) {
            if ([c.name isEqualToString:@"_m_h5_tk"] && c.value.length) sXRMtopTk = [c.value copy];
            else if ([c.name isEqualToString:@"_m_h5_tk_enc"] && c.value.length) sXRMtopTkEnc = [c.value copy];
        }
    }

    NSDictionary *json = [NSJSONSerialization JSONObjectWithData:respData options:0 error:nil];
    if (![json isKindOfClass:NSDictionary.class]) return nil;
    NSArray *retArr = [json[@"ret"] isKindOfClass:NSArray.class] ? json[@"ret"] : nil;
    NSString *ret0 = (retArr.count > 0 && [retArr.firstObject isKindOfClass:NSString.class]) ? retArr.firstObject : @"";
    BOOL tokenErr = [ret0 containsString:@"FAIL_SYS_TOKEN_EMPTY"]
                 || [ret0 containsString:@"FAIL_SYS_TOKEN_EXOIRED"]
                 || [ret0 containsString:@"FAIL_SYS_TOKEN_EXPIRED"]
                 || [ret0 containsString:@"FAIL_SYS_ILLEGAL_ACCESS"];
    if (tokenErr && attempt == 0) {
        return [self performMtopApi:api data:dataStr options:opts attempt:1];
    }
    BOOL ok = [ret0 hasPrefix:@"SUCCESS"];
    NSMutableDictionary *out = [NSMutableDictionary dictionary];
    out[@"ok"] = @(ok);
    out[@"data"] = json[@"data"] ?: @{};
    out[@"ret"] = retArr ?: @[];
    out[@"error"] = ok ? @"" : (ret0.length ? ret0 : @"MTOP_ERROR");
    NSData *od = [NSJSONSerialization dataWithJSONObject:out options:0 error:nil];
    if (!od) return nil;
    return [[NSString alloc] initWithData:od encoding:NSUTF8StringEncoding];
}

/* ---- run ---- */

- (XRHostOps)makeOps {
    XRHostOps ops;
    memset(&ops, 0, sizeof(ops));
    ops.ud = (__bridge void *)self;
    ops.rpc = xrhost_rpc;
    ops.mtop = xrhost_mtop;
    ops.http = xrhost_http;
    ops.configGet = xrhost_config_get;
    ops.configSet = xrhost_config_set;
    ops.kvGet = xrhost_kv_get;
    ops.kvSet = xrhost_kv_set;
    ops.log = xrhost_log;
    ops.notify = xrhost_notify;
    ops.authCode = xrhost_auth_code;
    ops.friendName = xrhost_friend_name;
    return ops;
}

/* Build the 4 module blobs, preferring the cloud-downloaded bytecode when present. */
- (int)buildModuleBlobs:(XRModuleBlob *)mods keep:(NSMutableArray<NSData *> *)keep {
    static const char *names[4] = { "GameTask.js", "AlipayThirdJumpTask.js", "AssistTask.js", "UnsupportedRpcTask.js" };
    static const unsigned char *embs[4] = { kXRModule_GameTask, kXRModule_AlipayThirdJumpTask, kXRModule_AssistTask, kXRModule_UnsupportedRpcTask };
    static const unsigned int lens[4] = { kXRModule_GameTask_LEN, kXRModule_AlipayThirdJumpTask_LEN, kXRModule_AssistTask_LEN, kXRModule_UnsupportedRpcTask_LEN };
    for (int i = 0; i < 4; i++) {
        NSString *nm = [NSString stringWithUTF8String:names[i]];
        NSData *local = [[XRCloudClient sharedClient] localScriptNamed:nm];
        mods[i].name = names[i];
        if (local.length) {
            [keep addObject:local];
            mods[i].data = local.bytes;
            mods[i].len = (unsigned int)local.length;
        } else {
            mods[i].data = embs[i];
            mods[i].len = lens[i];
        }
    }
    return 4;
}

- (void)runBytecode:(NSData *)bytecode
           fileName:(NSString *)fileName
        displayName:(nullable NSString *)displayName
                tag:(nullable NSString *)tag
  executeIntervalMs:(int)executeIntervalMs
         completion:(nullable XRJSEngineCompletion)completion {
    NSData *bc = [bytecode copy];
    NSString *dn = [displayName copy] ?: @"";
    NSString *tg = [tag copy] ?: @"";
    (void)fileName;
    dispatch_async(_queue, ^{
        @autoreleasepool {
            [self resetXRLog];
            XRHostOps ops = [self makeOps];

            NSString *uid = AntForestManager.sharedInstance.myUserId ?: @"";
            NSString *ver = NSBundle.mainBundle.infoDictionary[@"CFBundleShortVersionString"] ?: @"";
            const char *uidC = uid.UTF8String;
            const char *verC = ver.UTF8String;
            ops.userId = uidC ? uidC : "";
            ops.userName = "";
            ops.isRealName = 1;
            ops.isUserLarge = 0;
            ops.hostVersionName = verC ? verC : "";

            NSMutableArray<NSData *> *keep = [NSMutableArray array];
            XRModuleBlob mods[4];
            int nmods = [self buildModuleBlobs:mods keep:keep];

            char *err = xr_qjs_run((const unsigned char *)bc.bytes, (unsigned int)bc.length,
                                   dn.UTF8String, tg.UTF8String, executeIntervalMs,
                                   &ops, mods, nmods);
            NSString *errStr = nil;
            if (err) {
                errStr = [NSString stringWithUTF8String:err] ?: @"unknown error";
                free(err);
            }
            NSString *log = [self takeXRLog];
            BOOL ok = (errStr == nil);
            dispatch_async(dispatch_get_main_queue(), ^{
                if (completion) completion(ok, errStr, log);
            });
        }
    });
}

- (void)runAntOrchardWithCompletion:(nullable XRJSEngineCompletion)completion {
    NSData *bc = [[XRCloudClient sharedClient] localScriptNamed:@"AntOrchard.js"];
    if (!bc.length) bc = [NSData dataWithBytes:kXRScript_AntOrchard length:kXRScript_AntOrchard_LEN];
    [self runBytecode:bc
             fileName:@"AntOrchard.js"
          displayName:@"芭芭农场"
                  tag:@"芭芭农场"
    executeIntervalMs:2000
           completion:completion];
}

- (void)runSource:(NSString *)source
      displayName:(nullable NSString *)displayName
              tag:(nullable NSString *)tag
executeIntervalMs:(int)executeIntervalMs
       completion:(nullable XRJSEngineCompletion)completion {
    NSString *src = [source copy];
    NSString *dn = [displayName copy] ?: @"";
    NSString *tg = [tag copy] ?: @"";
    dispatch_async(_queue, ^{
        @autoreleasepool {
            [self resetXRLog];
            XRHostOps ops = [self makeOps];
            NSString *uid = AntForestManager.sharedInstance.myUserId ?: @"";
            NSString *ver = NSBundle.mainBundle.infoDictionary[@"CFBundleShortVersionString"] ?: @"";
            const char *uidC = uid.UTF8String;
            const char *verC = ver.UTF8String;
            ops.userId = uidC ? uidC : "";
            ops.userName = "";
            ops.isRealName = 1;
            ops.isUserLarge = 0;
            ops.hostVersionName = verC ? verC : "";

            NSMutableArray<NSData *> *keep = [NSMutableArray array];
            XRModuleBlob mods[4];
            int nmods = [self buildModuleBlobs:mods keep:keep];
            char *err = xr_qjs_run_source(src.UTF8String, dn.UTF8String, tg.UTF8String,
                                          executeIntervalMs, &ops, mods, nmods);
            NSString *errStr = nil;
            if (err) {
                errStr = [NSString stringWithUTF8String:err] ?: @"unknown error";
                free(err);
            }
            NSString *log = [self takeXRLog];
            BOOL ok = (errStr == nil);
            dispatch_async(dispatch_get_main_queue(), ^{
                if (completion) completion(ok, errStr, log);
            });
        }
    });
}

@end
