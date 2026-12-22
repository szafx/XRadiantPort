//
//  XRCloudClient.m
//  XRadiantPort — XRadiant cloud protocol client.
//
//  Implements (mirrors the verified Python protocol scripts):
//    - POST /app/user/check           -> sessionId + serverNonce + X-Wing KEM pk
//    - X-Wing encaps (ML-KEM-768 + X25519) + HKDF-SHA256 (sign/enc/script keys)
//    - POST /app/session/keyExchange  -> v4 session accepted
//    - v2 signed POST (X-Session-Id / X-Timestamp / X-Nonce / X-Body-SHA256 / X-Sig)
//    - envelope AES-256-GCM decrypt + script payload XChaCha20-Poly1305 decrypt
//    - POST /app/user/refresh         -> rotate token/refreshToken
//    - GET  /app/task/list            -> task list (scriptRevision)
//    - POST /app/v2/task/script/payload -> decrypted QuickJS bytecode
//

#import "XRCloudClient.h"
#import "XRCloudBootstrap.h"
#import "XRCloudCrypto.h"
#import "XRCloudLogin.h"
#import "crypto/xr_sha256.h"
#import "crypto/xr_aesgcm.h"
#import "crypto/xr_xchacha.h"

#include <string.h>
#include <stdlib.h>
#include <unistd.h>

static NSString *const kTokenKey = @"xr.cloud.token";
static NSString *const kRefreshKey = @"xr.cloud.refreshToken";
static NSString *const kTokenAtKey = @"xr.cloud.tokenAt";
static NSString *const kLastRefreshKey = @"xr.cloud.lastRefreshAt";
static NSString *const kProactiveHoursKey = @"xr.cloud.proactiveHours";
static NSString *const kBaseKey = @"xr.cloud.base";
static NSString *const kLastSyncKey = @"xr.cloud.lastSync";

static NSString *XRB64(const void *bytes, size_t len) {
    return [[NSData dataWithBytes:bytes length:len] base64EncodedStringWithOptions:0];
}

static NSData *XRFromB64(NSString *s) {
    if (![s isKindOfClass:NSString.class] || !s.length) return nil;
    return [[NSData alloc] initWithBase64EncodedString:s options:NSDataBase64DecodingIgnoreUnknownCharacters];
}

static NSString *XRStrVal(id v) {
    if ([v isKindOfClass:NSString.class]) return v;
    if ([v isKindOfClass:NSNumber.class]) return [(NSNumber *)v stringValue];
    return @"";
}

static void XRAppendU16Str(NSMutableData *md, id value) {
    NSData *b = [XRStrVal(value) dataUsingEncoding:NSUTF8StringEncoding];
    uint16_t len = (uint16_t)(b.length > 0xffff ? 0xffff : b.length);
    uint8_t hdr[2] = { (uint8_t)(len >> 8), (uint8_t)(len & 0xff) };
    [md appendBytes:hdr length:2];
    [md appendData:b];
}

@implementation XRCloudClient {
    NSString *_sid;
    NSData *_signKey;
    NSData *_encKey;
    NSData *_scriptKey;
    double _sessAbsMs;
    double _sessLastUseMs;
    BOOL _proactiveInFlight;
}

+ (instancetype)sharedClient {
    static XRCloudClient *inst = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        inst = [[XRCloudClient alloc] init];
    });
    return inst;
}

/* ---------------- credentials ---------------- */

- (NSString *)token {
    NSString *t = [[NSUserDefaults standardUserDefaults] stringForKey:kTokenKey];
    return t.length ? t : @XR_CLOUD_BOOT_TOKEN;
}

- (NSString *)refreshToken {
    NSString *t = [[NSUserDefaults standardUserDefaults] stringForKey:kRefreshKey];
    return t.length ? t : @XR_CLOUD_BOOT_REFRESH;
}

- (NSString *)base {
    NSString *b = [[NSUserDefaults standardUserDefaults] stringForKey:kBaseKey];
    return b.length ? b : @XR_CLOUD_DEFAULT_BASE;
}

- (BOOL)hasCredentials {
    return self.token.length > 0 && self.refreshToken.length > 0;
}

- (void)saveToken:(NSString *)token refresh:(NSString *)refresh {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    if (token.length) [d setObject:token forKey:kTokenKey];
    if (refresh.length) [d setObject:refresh forKey:kRefreshKey];
    double now = [[NSDate date] timeIntervalSince1970];
    [d setObject:@(now) forKey:kTokenAtKey];
    [d setObject:@(now) forKey:kLastRefreshKey];
}

- (void)resetCredentials {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    [d removeObjectForKey:kTokenKey];
    [d removeObjectForKey:kRefreshKey];
    [d removeObjectForKey:kTokenAtKey];
    _sid = nil; _signKey = nil; _encKey = nil; _scriptKey = nil;
    _sessAbsMs = 0; _sessLastUseMs = 0;
}

- (NSString *)credentialStatusText {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    NSString *t = [d stringForKey:kTokenKey];
    if (t.length) {
        double at = [d doubleForKey:kTokenAtKey];
        NSDateFormatter *f = [[NSDateFormatter alloc] init];
        f.dateFormat = @"MM-dd HH:mm";
        NSString *when = at > 0 ? [f stringFromDate:[NSDate dateWithTimeIntervalSince1970:at]] : @"?";
        return [NSString stringWithFormat:@"已登录（凭据 %@ 刷新）", when];
    }
    return @"使用内置凭据（可自动刷新）";
}

- (NSString *)lastSyncSummary {
    return [[NSUserDefaults standardUserDefaults] stringForKey:kLastSyncKey];
}

/* ---------------- HTTP ---------------- */

- (nullable NSDictionary *)httpJSON:(NSString *)method
                               path:(NSString *)path
                               body:(nullable NSData *)body
                              token:(nullable NSString *)token
                             status:(long *_Nullable)outStatus {
    NSURL *u = [NSURL URLWithString:[[self base] stringByAppendingString:path]];
    if (!u) return nil;
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:u
                                                        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                    timeoutInterval:30.0];
    req.HTTPMethod = method;
    [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    if (token.length) [req setValue:[@"Bearer " stringByAppendingString:token] forHTTPHeaderField:@"Authorization"];
    if (body.length) req.HTTPBody = body;

    __block NSData *respData = nil;
    __block long status = 0;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    NSURLSessionDataTask *task = [[NSURLSession sharedSession] dataTaskWithRequest:req
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            (void)error;
            respData = data;
            if ([response isKindOfClass:NSHTTPURLResponse.class]) {
                status = (long)[(NSHTTPURLResponse *)response statusCode];
            }
            dispatch_semaphore_signal(sem);
        }];
    [task resume];
    if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(35.0 * NSEC_PER_SEC))) != 0) {
        [task cancel];
        return nil;
    }
    if (outStatus) *outStatus = status;
    if (!respData.length) return nil;
    id obj = [NSJSONSerialization JSONObjectWithData:respData options:0 error:nil];
    return [obj isKindOfClass:NSDictionary.class] ? obj : nil;
}

/* ---------------- token refresh ---------------- */

- (BOOL)refreshTokenNow:(NSString *_Nullable *_Nullable)errOut {
    @synchronized (self) {
        NSDictionary *body = @{ @"refreshToken": self.refreshToken, @"deviceId": @XR_CLOUD_BOOT_DEVICE_ID };
        NSData *bd = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
        NSDictionary *resp = [self httpJSON:@"POST" path:@"/app/user/refresh" body:bd token:nil status:NULL];
        if ([resp[@"code"] integerValue] == 200 && [resp[@"data"] isKindOfClass:NSDictionary.class]) {
            NSString *t = resp[@"data"][@"token"];
            NSString *rt = resp[@"data"][@"refreshToken"];
            if (t.length) {
                [self saveToken:t refresh:rt];
                return YES;
            }
        }
        if (errOut) *errOut = [NSString stringWithFormat:@"刷新令牌失败: %@", resp[@"msg"] ?: @"未知错误"];
        return NO;
    }
}

- (void)proactiveRefreshIfDueWithCompletion:(nullable void (^)(BOOL refreshed, BOOL ok, NSString * _Nullable message))completion {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
        double hours = 12.0;
        id cfg = [d objectForKey:kProactiveHoursKey];
        if ([cfg respondsToSelector:@selector(doubleValue)] && [cfg doubleValue] > 0.05) hours = [cfg doubleValue];
        double now = [[NSDate date] timeIntervalSince1970];
        double last = [d doubleForKey:kLastRefreshKey];
        if (last > 0 && (now - last) < hours * 3600.0) {
            if (completion) completion(NO, YES, nil);
            return;
        }
        BOOL busy = NO;
        @synchronized (self) {
            busy = _proactiveInFlight;
            if (!busy) _proactiveInFlight = YES;
        }
        if (busy) {
            if (completion) completion(NO, YES, @"refresh in flight");
            return;
        }
        NSString *err = nil;
        BOOL ok = [self refreshTokenNow:&err];
        @synchronized (self) { _proactiveInFlight = NO; }
        NSLog(@"[XRCloud] proactive refresh %@ (%@)", ok ? @"ok" : @"failed", ok ? @"token 已轮换" : (err ?: @""));
        if (completion) completion(YES, ok, ok ? @"refreshToken 已轮换" : (err ?: @"刷新失败"));
    });
}

/* ---------------- full login (cap captcha via WKWebView) ---------------- */

- (BOOL)loginNewWithCapToken:(NSString *)capToken errText:(NSString *_Nullable *_Nullable)errOut {
    NSDictionary *body = @{
        @"username": @XR_CLOUD_BOOT_USER_NAME,
        @"password": @XR_CLOUD_BOOT_PASSWORD_ENC,
        @"capToken": capToken ?: @"",
        @"clientType": @"android",
        @"deviceId": @XR_CLOUD_BOOT_DEVICE_ID,
    };
    NSData *bd = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    NSDictionary *resp = [self httpJSON:@"POST" path:@"/app/user/loginNew" body:bd token:nil status:NULL];
    if ([resp[@"code"] integerValue] == 200 && [resp[@"data"] isKindOfClass:NSDictionary.class]) {
        NSString *t = resp[@"data"][@"token"];
        NSString *rt = resp[@"data"][@"refreshToken"];
        if (t.length) {
            [self saveToken:t refresh:rt];
            _sid = nil; _signKey = nil; _encKey = nil; _scriptKey = nil;
            return YES;
        }
    }
    if (errOut) *errOut = [NSString stringWithFormat:@"登录失败: %@", resp[@"msg"] ?: @"未知响应"];
    return NO;
}

- (void)reloginWithCompletion:(nullable XRCloudSyncCompletion)completion {
    NSString *ep = [[self base] stringByAppendingString:@"/cap/"];
    dispatch_async(dispatch_get_main_queue(), ^{
        [XRCloudLogin requestCapTokenForEndpoint:ep completion:^(NSString * _Nullable capToken, NSString * _Nullable err) {
            if (!capToken.length) {
                if (completion) completion(NO, err ?: @"cap 验证失败");
                return;
            }
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                NSString *lerr = nil;
                BOOL ok = [self loginNewWithCapToken:capToken errText:&lerr];
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (completion) completion(ok, ok ? @"已重新登录（token 已更新）" : (lerr ?: @"登录失败"));
                });
            });
        }];
    });
}

/* ---------------- session handshake (X-Wing) ---------------- */

- (BOOL)ensureSession:(NSString *_Nullable *_Nullable)errOut {
    double nowMs = [[NSDate date] timeIntervalSince1970] * 1000.0;
    if (_sid.length && _signKey.length == 32 &&
        nowMs < _sessAbsMs - 60000 &&
        (nowMs - _sessLastUseMs) < 45.0 * 60.0 * 1000.0) {
        return YES;
    }
    _sid = nil; _signKey = nil; _encKey = nil; _scriptKey = nil;

    NSDictionary *checkBody = @{ @"userId": @XR_CLOUD_BOOT_USER_ID, @"userName": @XR_CLOUD_BOOT_USER_NAME };
    NSData *cbd = [NSJSONSerialization dataWithJSONObject:checkBody options:0 error:nil];
    NSDictionary *resp = [self httpJSON:@"POST" path:@"/app/user/check" body:cbd token:self.token status:NULL];
    if ([resp[@"code"] integerValue] != 200) {
        /* token may have expired: refresh and retry once */
        if ([self refreshTokenNow:NULL]) {
            resp = [self httpJSON:@"POST" path:@"/app/user/check" body:cbd token:self.token status:NULL];
        }
    }
    if ([resp[@"code"] integerValue] != 200) {
        if (errOut) *errOut = [NSString stringWithFormat:@"会话握手失败: %@", resp[@"msg"] ?: @"token 无效"];
        return NO;
    }
    NSDictionary *d = resp[@"data"];
    if (![d isKindOfClass:NSDictionary.class]) {
        if (errOut) *errOut = @"握手响应缺少 data";
        return NO;
    }
    NSString *sid = d[@"sessionId"];
    NSData *serverNonce = XRFromB64(d[@"serverNonce"]);
    NSData *kemPk = XRFromB64(d[@"serverKemPublicKey"]);
    if (![sid isKindOfClass:NSString.class] || !sid.length ||
        serverNonce.length != 16 || kemPk.length != 1216) {
        if (errOut) *errOut = @"握手响应异常（会话参数缺失）";
        return NO;
    }

    uint8_t clientNonce[16];
    arc4random_buf(clientNonce, 16);
    uint8_t ct[1120];
    uint8_t ss[32];
    if (xr_cloud_xwing_encaps((const uint8_t *)kemPk.bytes, ct, ss) != 0) {
        if (errOut) *errOut = @"X-Wing 封装失败";
        return NO;
    }

    uint8_t salt[32];
    memcpy(salt, clientNonce, 16);
    memcpy(salt + 16, serverNonce.bytes, 16);
    uint8_t binding[1216 + 1120];
    memcpy(binding, kemPk.bytes, 1216);
    memcpy(binding + 1216, ct, 1120);

    uint8_t keySign[32], keyEnc[32], keyScript[32];
    {
        const char *labs[3] = { "XRadiant app sign v3", "XRadiant app enc v3", "XRadiant app script v1" };
        uint8_t *outs[3] = { keySign, keyEnc, keyScript };
        for (int i = 0; i < 3; i++) {
            uint8_t info[64 + sizeof(binding)];
            size_t ll = strlen(labs[i]);
            memcpy(info, labs[i], ll);
            memcpy(info + ll, binding, sizeof(binding));
            xr_hkdf_sha256_32(ss, 32, salt, 32, info, ll + sizeof(binding), outs[i]);
        }
    }

    long long ts = (long long)nowMs;
    uint8_t hKem[32], hCt[32];
    xr_sha256(kemPk.bytes, kemPk.length, hKem);
    xr_sha256(ct, sizeof(ct), hCt);
    NSString *content = [@[
        @"XRADIANT-KEY-EXCHANGE-V3",
        sid,
        [NSString stringWithFormat:@"%lld", ts],
        XRB64(clientNonce, 16),
        d[@"serverNonce"],
        @XR_CLOUD_BOOT_USER_ID,
        @"v4",
        @"X-Wing",
        @"xwing-hkdf-sha256-v1",
        XRB64(hKem, 32),
        XRB64(hCt, 32),
    ] componentsJoinedByString:@"\n"];
    NSData *cd = [content dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t mac[32];
    xr_hmac_sha256(keySign, 32, cd.bytes, cd.length, mac);

    NSDictionary *kx = @{
        @"sessionId": sid,
        @"clientNonce": XRB64(clientNonce, 16),
        @"timestamp": @(ts),
        @"sessionCryptoVersion": @"v4",
        @"keyAgreement": @"X-Wing",
        @"clientEcdhPublicKey": @"",
        @"kemCiphertext": XRB64(ct, sizeof(ct)),
        @"mac": XRB64(mac, 32),
    };
    NSData *kxd = [NSJSONSerialization dataWithJSONObject:kx options:0 error:nil];
    NSDictionary *r2 = [self httpJSON:@"POST" path:@"/app/session/keyExchange" body:kxd token:self.token status:NULL];
    if ([r2[@"code"] integerValue] != 200) {
        if (errOut) *errOut = [NSString stringWithFormat:@"keyExchange 失败: %@", r2[@"msg"] ?: @"?"];
        return NO;
    }

    _sid = [sid copy];
    _signKey = [NSData dataWithBytes:keySign length:32];
    _encKey = [NSData dataWithBytes:keyEnc length:32];
    _scriptKey = [NSData dataWithBytes:keyScript length:32];
    _sessAbsMs = [d[@"absoluteExpiresAt"] doubleValue];
    _sessLastUseMs = nowMs;
    return YES;
}

/* ---------------- v2 signed POST ---------------- */

- (nullable NSDictionary *)signedPost:(NSString *)path
                                 body:(NSDictionary *)body
                               outCtx:(NSMutableDictionary *_Nullable *_Nullable)outCtx
                              errText:(NSString *_Nullable *_Nullable)errOut {
    if (![self ensureSession:errOut]) return nil;
    NSData *bodyData = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    if (!bodyData) {
        if (errOut) *errOut = @"请求体序列化失败";
        return nil;
    }
    long long ts = (long long)([[NSDate date] timeIntervalSince1970] * 1000.0);
    uint8_t nonceRaw[16];
    arc4random_buf(nonceRaw, 16);
    NSString *nonceB64 = XRB64(nonceRaw, 16);
    uint8_t bh[32];
    xr_sha256(bodyData.bytes, bodyData.length, bh);
    NSString *bodyHash = XRB64(bh, 32);

    NSString *content = [@[
        @"XRADIANT-REQUEST-V2",
        @"POST",
        path,
        @"",
        bodyHash,
        [NSString stringWithFormat:@"%lld", ts],
        nonceB64,
        _sid,
    ] componentsJoinedByString:@"\n"];
    NSData *cd = [content dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t sig[32];
    xr_hmac_sha256(_signKey.bytes, 32, cd.bytes, cd.length, sig);

    NSURL *u = [NSURL URLWithString:[[self base] stringByAppendingString:path]];
    if (!u) return nil;
    NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:u
                                                        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                    timeoutInterval:30.0];
    req.HTTPMethod = @"POST";
    [req setValue:@"application/json;charset=UTF-8" forHTTPHeaderField:@"Content-Type"];
    [req setValue:[@"Bearer " stringByAppendingString:self.token] forHTTPHeaderField:@"Authorization"];
    [req setValue:_sid forHTTPHeaderField:@"X-Session-Id"];
    [req setValue:[NSString stringWithFormat:@"%lld", ts] forHTTPHeaderField:@"X-Timestamp"];
    [req setValue:nonceB64 forHTTPHeaderField:@"X-Nonce"];
    [req setValue:bodyHash forHTTPHeaderField:@"X-Body-SHA256"];
    [req setValue:XRB64(sig, 32) forHTTPHeaderField:@"X-Sig"];
    req.HTTPBody = bodyData;

    __block NSData *respData = nil;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    NSURLSessionDataTask *task = [[NSURLSession sharedSession] dataTaskWithRequest:req
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            (void)response; (void)error;
            respData = data;
            dispatch_semaphore_signal(sem);
        }];
    [task resume];
    if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(35.0 * NSEC_PER_SEC))) != 0) {
        [task cancel];
        if (errOut) *errOut = @"请求超时";
        return nil;
    }
    _sessLastUseMs = [[NSDate date] timeIntervalSince1970] * 1000.0;
    if (!respData.length) {
        if (errOut) *errOut = @"空响应";
        return nil;
    }
    id obj = [NSJSONSerialization JSONObjectWithData:respData options:0 error:nil];
    if (![obj isKindOfClass:NSDictionary.class]) {
        if (errOut) *errOut = @"响应不是 JSON 对象";
        return nil;
    }
    if (outCtx) {
        *outCtx = [@{ @"nonce": nonceB64, @"bodyHash": bodyHash, @"path": path, @"ts": @(ts) } mutableCopy];
    }
    return obj;
}

- (nullable NSDictionary *)signedPostWithRetry:(NSString *)path
                                          body:(NSDictionary *)body
                                          ctx:(NSMutableDictionary *_Nullable *_Nullable)ctxOut
                                      errText:(NSString *_Nullable *_Nullable)errOut {
    NSString *lastErr = nil;
    for (int attempt = 0; attempt < 4; attempt++) {
        NSMutableDictionary *ctx = nil;
        NSString *err = nil;
        NSDictionary *resp = [self signedPost:path body:body outCtx:&ctx errText:&err];
        if (!resp) {
            lastErr = err ?: @"请求失败";
            _sid = nil;
            continue;
        }
        NSInteger code = [resp[@"code"] integerValue];
        if (code == 200) {
            if (ctxOut) *ctxOut = ctx;
            return resp;
        }
        NSString *msg = [resp[@"msg"] isKindOfClass:NSString.class] ? resp[@"msg"] : @"";
        lastErr = [NSString stringWithFormat:@"code=%ld %@", (long)code, msg];
        if (code == 401) {
            [self refreshTokenNow:NULL];
            _sid = nil;
            continue;
        }
        if ([msg containsString:@"SESSION"] || [msg containsString:@"SIG"] || [msg containsString:@"会话"]) {
            _sid = nil;
            continue;
        }
        if (code == 429 || code == 525) {
            sleep(10);
            continue;
        }
        if (errOut) *errOut = lastErr;
        return nil;
    }
    if (errOut) *errOut = lastErr ?: @"重试后仍失败";
    return nil;
}

/* ---------------- decryption ---------------- */

- (nullable NSData *)decryptEnvelope:(NSDictionary *)data
                                 ctx:(NSDictionary *)ctx
                                path:(NSString *)path
                             errText:(NSString *_Nullable *_Nullable)errOut {
    if (![data isKindOfClass:NSDictionary.class]) {
        if (errOut) *errOut = @"信封缺失";
        return nil;
    }
    NSData *iv = XRFromB64(data[@"iv"]);
    NSData *ctAll = XRFromB64(data[@"ciphertext"]);
    if (iv.length < 12 || ctAll.length <= 16) {
        if (errOut) *errOut = @"信封字段缺失";
        return nil;
    }
    NSData *ct = [ctAll subdataWithRange:NSMakeRange(0, ctAll.length - 16)];
    NSData *tag = [ctAll subdataWithRange:NSMakeRange(ctAll.length - 16, 16)];
    NSString *rn = [data[@"responseNonce"] isKindOfClass:NSString.class] ? data[@"responseNonce"] : @"";
    NSString *rt = [NSString stringWithFormat:@"%lld", [data[@"responseTimestamp"] longLongValue]];
    NSString *aadStr = [@[
        @"XRADIANT-RESPONSE-V2",
        _sid ?: @"",
        ctx[@"nonce"] ?: @"",
        rn,
        rt,
        path,
        ctx[@"bodyHash"] ?: @"",
    ] componentsJoinedByString:@"\n"];
    NSData *aad = [aadStr dataUsingEncoding:NSUTF8StringEncoding];
    NSMutableData *pt = [NSMutableData dataWithLength:ct.length];
    if (!pt) { if (errOut) *errOut = @"内存不足"; return nil; }
    int r = xr_aes256gcm_decrypt(_encKey.bytes, iv.bytes, iv.length,
                                 aad.bytes, aad.length,
                                 ct.bytes, ct.length, tag.bytes, 16, pt.mutableBytes);
    if (r != 0) {
        if (errOut) *errOut = @"响应解密失败（AES-GCM 校验不过）";
        return nil;
    }
    return pt;
}

- (nullable NSData *)decryptScriptPayload:(NSDictionary *)j errText:(NSString *_Nullable *_Nullable)errOut {
    if (![j isKindOfClass:NSDictionary.class]) {
        if (errOut) *errOut = @"脚本信封不是 JSON 对象";
        return nil;
    }
    NSData *iv = XRFromB64(j[@"iv"]);
    NSData *ctAll = XRFromB64(j[@"ciphertext"]);
    if (iv.length != 24 || ctAll.length <= 16) {
        if (errOut) *errOut = @"脚本密文格式异常";
        return nil;
    }
    NSData *ct = [ctAll subdataWithRange:NSMakeRange(0, ctAll.length - 16)];
    NSData *tag = [ctAll subdataWithRange:NSMakeRange(ctAll.length - 16, 16)];

    static const char aadPrefix[] = "XRADIANT-SCRIPT-AAD-V1";
    NSMutableData *aad = [NSMutableData dataWithBytes:aadPrefix length:strlen(aadPrefix)];
    uint8_t zero = 0;
    [aad appendBytes:&zero length:1];
    XRAppendU16Str(aad, j[@"schemaVersion"]);
    XRAppendU16Str(aad, j[@"sessionId"]);
    XRAppendU16Str(aad, j[@"hostId"]);
    XRAppendU16Str(aad, j[@"taskId"]);
    XRAppendU16Str(aad, j[@"taskRevision"]);
    XRAppendU16Str(aad, j[@"bytecodeFormatId"]);

    NSMutableData *pt = [NSMutableData dataWithLength:ct.length];
    if (!pt) { if (errOut) *errOut = @"内存不足"; return nil; }
    int r = xr_xchacha20poly1305_decrypt(_scriptKey.bytes, iv.bytes,
                                         aad.bytes, aad.length,
                                         ct.bytes, ct.length, tag.bytes, 16, pt.mutableBytes);
    if (r != 0) {
        if (errOut) *errOut = @"脚本解密失败（XChaCha20-Poly1305 校验不过）";
        return nil;
    }
    return pt;
}

/* ---------------- local script cache ---------------- */

- (NSString *)scriptsDir {
    NSFileManager *fm = [NSFileManager defaultManager];
    NSURL *u = [fm URLForDirectory:NSDocumentDirectory inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
    NSString *base = u ? u.path : NSTemporaryDirectory();
    NSString *dir = [base stringByAppendingPathComponent:@"xradiant-scripts"];
    [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

- (NSString *)pathForScript:(NSString *)name {
    return [[self scriptsDir] stringByAppendingPathComponent:[name stringByAppendingString:@".qbc"]];
}

- (NSString *)manifestPath {
    return [[self scriptsDir] stringByAppendingPathComponent:@"_manifest.json"];
}

- (NSMutableDictionary *)loadManifest {
    NSData *d = [NSData dataWithContentsOfFile:[self manifestPath]];
    if (!d.length) return [NSMutableDictionary dictionary];
    id obj = [NSJSONSerialization JSONObjectWithData:d options:0 error:nil];
    return [obj isKindOfClass:NSDictionary.class] ? [obj mutableCopy] : [NSMutableDictionary dictionary];
}

- (void)saveManifest:(NSDictionary *)manifest {
    NSData *d = [NSJSONSerialization dataWithJSONObject:manifest options:0 error:nil];
    if (d) [d writeToFile:[self manifestPath] atomically:YES];
}

- (nullable NSData *)localScriptNamed:(NSString *)name {
    if (!name.length) return nil;
    NSData *d = [NSData dataWithContentsOfFile:[self pathForScript:name]];
    return d.length ? d : nil;
}

- (nullable NSString *)localRevisionForScriptNamed:(NSString *)name {
    NSDictionary *m = [self loadManifest];
    NSDictionary *e = m[name];
    return [e isKindOfClass:NSDictionary.class] ? e[@"revision"] : nil;
}

/* ---------------- sync ---------------- */

- (BOOL)syncScriptsSync:(NSString *_Nullable *_Nullable)errOut
               progress:(void (^ _Nullable)(NSInteger done, NSInteger total, NSString *name))progress {
    NSString *err = nil;
    if (![self ensureSession:&err]) {
        /* token/refresh chain dead — try a full cap-captcha login once, then retry the handshake */
        __block BOOL lgOK = NO;
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        [self reloginWithCompletion:^(BOOL ok, NSString * _Nullable msg) {
            (void)msg;
            lgOK = ok;
            dispatch_semaphore_signal(sem);
        }];
        dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(120.0 * NSEC_PER_SEC)));
        if (!lgOK) {
            if (errOut) *errOut = err;
            return NO;
        }
        if (![self ensureSession:&err]) {
            if (errOut) *errOut = err;
            return NO;
        }
    }
    NSDictionary *tl = [self httpJSON:@"GET" path:@"/app/task/list" body:nil token:self.token status:NULL];
    NSArray *tasks = nil;
    if ([tl[@"code"] integerValue] != 200) {
        if ([tl[@"code"] integerValue] == 401 && [self refreshTokenNow:NULL]) {
            _sid = nil;
            tl = [self httpJSON:@"GET" path:@"/app/task/list" body:nil token:self.token status:NULL];
        }
    }
    if ([tl[@"data"] isKindOfClass:NSArray.class]) tasks = tl[@"data"];
    if (!tasks) {
        if (errOut) *errOut = [NSString stringWithFormat:@"拉取任务列表失败: %@", tl[@"msg"] ?: @"?"];
        return NO;
    }

    NSMutableDictionary *manifest = [self loadManifest];
    NSMutableArray<NSDictionary *> *todo = [NSMutableArray array];
    for (NSDictionary *t in tasks) {
        if (![t isKindOfClass:NSDictionary.class]) continue;
        id rm = t[@"reqMethod"];
        id rev = t[@"scriptRevision"];
        if (![rm isKindOfClass:NSString.class] || ![(NSString *)rm hasSuffix:@".js"]) continue;
        if (![rev isKindOfClass:NSString.class] || ![(NSString *)rev length]) continue;
        NSDictionary *local = manifest[rm];
        NSString *lrev = [local isKindOfClass:NSDictionary.class] ? local[@"revision"] : nil;
        BOOL haveFile = [[NSFileManager defaultManager] fileExistsAtPath:[self pathForScript:(NSString *)rm]];
        if (haveFile && [lrev isEqualToString:(NSString *)rev]) continue;
        [todo addObject:@{ @"id": t[@"id"] ?: @0, @"reqMethod": rm, @"revision": rev }];
    }

    NSInteger total = (NSInteger)todo.count;
    NSInteger done = 0, failed = 0;
    NSFileManager *fm = [NSFileManager defaultManager];
    for (NSDictionary *item in todo) {
        NSString *name = item[@"reqMethod"];
        NSDictionary *body = @{
            @"taskId": item[@"id"],
            @"taskRevision": item[@"revision"],
            @"hostId": @"ALIPAY",
        };
        NSMutableDictionary *ctx = nil;
        NSString *rerr = nil;
        NSDictionary *resp = [self signedPostWithRetry:@"/app/v2/task/script/payload" body:body ctx:&ctx errText:&rerr];
        if (!resp) {
            failed++;
            NSLog(@"[XRCloud] payload %@ 失败: %@", name, rerr);
            continue;
        }
        NSString *perr = nil;
        NSData *layer1 = [self decryptEnvelope:resp[@"data"]
                                           ctx:ctx
                                          path:@"/app/v2/task/script/payload"
                                       errText:&perr];
        if (!layer1) {
            failed++;
            NSLog(@"[XRCloud] %@ 信封解密失败: %@", name, perr);
            continue;
        }
        id j = [NSJSONSerialization JSONObjectWithData:layer1 options:0 error:nil];
        NSData *qbc = [self decryptScriptPayload:(NSDictionary *)j errText:&perr];
        if (!qbc) {
            failed++;
            NSLog(@"[XRCloud] %@ 脚本解密失败: %@", name, perr);
            continue;
        }
        if (![qbc writeToFile:[self pathForScript:name] atomically:YES]) {
            failed++;
            continue;
        }
        (void)fm;
        manifest[name] = @{
            @"revision": item[@"revision"],
            @"size": @(qbc.length),
            @"time": @([[NSDate date] timeIntervalSince1970]),
        };
        done++;
        if (progress) progress(done, total, name);
        usleep(350 * 1000);
    }
    [self saveManifest:manifest];

    NSDateFormatter *f = [[NSDateFormatter alloc] init];
    f.dateFormat = @"MM-dd HH:mm";
    NSString *summary = [NSString stringWithFormat:@"%@ 更新 %ld 个脚本%@",
                         [f stringFromDate:[NSDate date]], (long)done,
                         failed ? [NSString stringWithFormat:@"（失败 %ld）", (long)failed] : @""];
    [[NSUserDefaults standardUserDefaults] setObject:summary forKey:kLastSyncKey];
    if (errOut) *errOut = failed ? summary : nil;
    return failed == 0;
}

- (void)syncScriptsWithCompletion:(nullable XRCloudSyncCompletion)completion {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        NSString *err = nil;
        BOOL ok = [self syncScriptsSync:&err progress:nil];
        NSString *msg = ok ? ([self lastSyncSummary] ?: @"更新完成") : (err ?: @"更新失败");
        dispatch_async(dispatch_get_main_queue(), ^{
            if (completion) completion(ok, msg);
        });
    });
}

@end
