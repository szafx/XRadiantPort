//
//  XRJSEngine.m
//  Minimal XRadiant-compatible QuickJS runtime (QuickJS fork bytecode, BC_VERSION 0x43).
//

#import "XRJSEngine.h"
#import "XRH5Bridge.h"
#import "quickjs.h"

#include <unistd.h>

static JSRuntime *gRT = NULL;
static JSContext *gCtx = NULL;
static NSMutableString *gLogBuf = nil;
static NSMutableDictionary<NSString *, NSString *> *gExtStore = nil;

static void xr_logfmt(NSString *s) {
    if (!s) return;
    if (gLogBuf) {
        if (gLogBuf.length > 60000) {
            [gLogBuf deleteCharactersInRange:NSMakeRange(0, gLogBuf.length - 40000)];
        }
        [gLogBuf appendString:s];
        [gLogBuf appendString:@"\n"];
    }
    NSLog(@"[XRPort][JS] %@", s);
}

static NSString *XRJSString(JSContext *ctx, JSValueConst v) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return nil;
    const char *s = JS_ToCString(ctx, v);
    if (!s) return nil;
    NSString *r = [NSString stringWithUTF8String:s];
    JS_FreeCString(ctx, s);
    return r ?: @"";
}

static NSString *XRJSJSONString(JSContext *ctx, JSValueConst v) {
    JSValue j = JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsException(j) || JS_IsUndefined(j)) {
        if (JS_IsException(j)) JS_FreeValue(ctx, JS_GetException(ctx));
        return nil;
    }
    const char *s = JS_ToCString(ctx, j);
    NSString *r = s ? [NSString stringWithUTF8String:s] : nil;
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, j);
    return r;
}

static JSValue XRJSValueFromJSON(JSContext *ctx, NSString *json) {
    if (!json.length) return JS_NULL;
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    JSValue v = JS_ParseJSON(ctx, (const char *)d.bytes, d.length, "<xr-rpc>");
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_NULL;
    }
    return v;
}

static NSString *XRExceptionText(JSContext *ctx) {
    JSValue e = JS_GetException(ctx);
    NSString *s = XRJSString(ctx, e);
    JSValue st = JS_GetPropertyStr(ctx, e, "stack");
    NSString *stk = XRJSString(ctx, st);
    JS_FreeValue(ctx, st);
    JS_FreeValue(ctx, e);
    if (stk.length) return [NSString stringWithFormat:@"%@\n%@", s ?: @"", stk];
    return s ?: @"unknown JS exception";
}

// Convert the JS argument into the requestData JSON text (mirrors XR/Android lq.n wrapping "[{%s}]").
static NSString *XRArgDataString(JSContext *ctx, JSValueConst v, BOOL wrap) {
    NSString *s = nil;
    if (JS_IsString(v)) {
        s = XRJSString(ctx, v);
    } else if (JS_IsUndefined(v) || JS_IsNull(v)) {
        s = @"";
    } else {
        s = XRJSJSONString(ctx, v) ?: @"";
    }
    if (wrap) {
        return [NSString stringWithFormat:@"[{%@}]", s];
    }
    return s;
}

static id XRApiRequestDataFromText(NSString *text) {
    if (!text.length) return @[];
    NSData *d = [text dataUsingEncoding:NSUTF8StringEncoding];
    id obj = nil;
    @try {
        obj = [NSJSONSerialization JSONObjectWithData:d options:0 error:nil];
    } @catch (NSException *e) {
        obj = nil;
    }
    if ([obj isKindOfClass:NSArray.class]) return obj;
    if ([obj isKindOfClass:NSDictionary.class]) return @[obj];
    return @[];
}

// ---------------------------------------------------------------------------
// requestString family
// magic: 0 = requestString, 1 = requestStringNew, 2 = requestStringAll,
//        3 = requestStringAllNew, 4 = requestStringAllList
// family wrap: 0/2/4 wrap data into "[{...}]" before sending (same as Android lq.n)
// ---------------------------------------------------------------------------
static JSValue xr_request_cb(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data) {
    if (argc < 1) return JS_NULL;
    NSString *op = XRJSString(ctx, argv[0]) ?: @"";

    if (magic == 4) {
        // requestStringAllList(op, arrayOfDataStrings, sleepMs)
        JSValue arr = (argc > 1) ? argv[1] : JS_UNDEFINED;
        uint32_t n = 0;
        JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
        JS_ToUint32(ctx, &n, lv);
        JS_FreeValue(ctx, lv);
        if (n > 200) n = 200;
        JSValue out = JS_NewArray(ctx);
        for (uint32_t i = 0; i < n; i++) {
            JSValue item = JS_GetPropertyUint32(ctx, arr, i);
            NSString *ds = XRArgDataString(ctx, item, YES);
            JS_FreeValue(ctx, item);
            id rd = XRApiRequestDataFromText(ds);
            NSDictionary *resp = [[XRH5Bridge sharedBridge] callRPC:op requestData:rd timeout:20.0];
            JSValue rv = JS_NULL;
            if (resp) {
                NSData *jd = [NSJSONSerialization dataWithJSONObject:resp options:0 error:nil];
                if (jd) {
                    NSString *js = [[NSString alloc] initWithData:jd encoding:NSUTF8StringEncoding];
                    rv = XRJSValueFromJSON(ctx, js);
                }
            }
            JS_SetPropertyUint32(ctx, out, i, rv);
        }
        return out;
    }

    BOOL wrap = (magic == 0 || magic == 2);
    NSString *dataStr;
    if (argc > 1) {
        dataStr = XRArgDataString(ctx, argv[1], wrap);
    } else {
        dataStr = wrap ? @"[{}]" : @"";
    }

    double sleepMs = 2000;
    if (argc > 2) {
        double d = 0;
        if (JS_ToFloat64(ctx, &d, argv[2]) == 0 && d >= 0 && d < 1e7) sleepMs = d;
    }

    id rd = XRApiRequestDataFromText(dataStr);
    NSDictionary *resp = [[XRH5Bridge sharedBridge] callRPC:op requestData:rd timeout:20.0];

    if (sleepMs > 0) {
        double s = sleepMs > 8000 ? 8000 : sleepMs;
        usleep((useconds_t)(s * 1000.0));
    }

    if (!resp) return JS_NULL;

    // mirror Android lq.g: a response with success=false is treated as failure -> null
    id succ = resp[@"success"];
    if ([succ isKindOfClass:NSNumber.class] && ![succ boolValue]) {
        xr_logfmt([NSString stringWithFormat:@"RPC fail %@ resp=%@", op, resp]);
        return JS_NULL;
    }
    NSData *jd = [NSJSONSerialization dataWithJSONObject:resp options:0 error:nil];
    if (!jd) return JS_NULL;
    NSString *js = [[NSString alloc] initWithData:jd encoding:NSUTF8StringEncoding];
    return XRJSValueFromJSON(ctx, js);
}

// ---------------------------------------------------------------------------
// generic utility callbacks
// ---------------------------------------------------------------------------
enum {
    XRU_STUB_NULL = 0,
    XRU_STUB_UNDEF = 1,
    XRU_STUB_TRUE = 2,
    XRU_STUB_FALSE = 3,
    XRU_STUB_EMPTYSTR = 4,
    XRU_STUB_EMPTYARR = 5,
    XRU_STUB_ZERO = 6,
    XRU_RANDSTR = 20,
    XRU_RANDINT = 21,
    XRU_B64ENC = 22,
    XRU_B64DEC = 23,
    XRU_B64CONCAT = 24,
    XRU_DATEFMT = 25,
    XRU_DATEDIFF = 26,
    XRU_SERVERTIME = 27,
    XRU_EXTSAVE = 30,
    XRU_EXTGET = 31,
    XRU_EXTGETLIST = 32,
    XRU_URLPARAM = 33,
    XRU_LOG = 40,
};

static JSValue xr_util_cb(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data) {
    switch (magic) {
        case XRU_STUB_NULL: return JS_NULL;
        case XRU_STUB_UNDEF: return JS_UNDEFINED;
        case XRU_STUB_TRUE: return JS_TRUE;
        case XRU_STUB_FALSE: return JS_FALSE;
        case XRU_STUB_EMPTYSTR: return JS_NewString(ctx, "");
        case XRU_STUB_EMPTYARR: return JS_NewArray(ctx);
        case XRU_STUB_ZERO: return JS_NewInt32(ctx, 0);
        case XRU_RANDSTR: {
            int len = 16;
            if (argc > 0) {
                int32_t l = 0;
                if (JS_ToInt32(ctx, &l, argv[0]) == 0 && l > 0 && l <= 256) len = l;
            }
            static const char chars[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
            char buf[257];
            for (int i = 0; i < len; i++) buf[i] = chars[arc4random_uniform(sizeof(chars) - 1)];
            buf[len] = 0;
            return JS_NewString(ctx, buf);
        }
        case XRU_RANDINT: {
            int32_t a = 0, b = 100;
            if (argc > 0) JS_ToInt32(ctx, &a, argv[0]);
            if (argc > 1) JS_ToInt32(ctx, &b, argv[1]);
            if (b < a) { int32_t t = a; a = b; b = t; }
            int32_t r = a + (int32_t)arc4random_uniform((uint32_t)(b - a + 1));
            return JS_NewInt32(ctx, r);
        }
        case XRU_B64ENC: {
            NSString *s = argc > 0 ? XRJSString(ctx, argv[0]) : @"";
            NSData *d = [s dataUsingEncoding:NSUTF8StringEncoding] ?: [NSData data];
            return JS_NewString(ctx, [[d base64EncodedStringWithOptions:0] UTF8String]);
        }
        case XRU_B64DEC: {
            NSString *s = argc > 0 ? XRJSString(ctx, argv[0]) : @"";
            NSData *d = [[NSData alloc] initWithBase64EncodedString:s ?: @"" options:NSDataBase64DecodingIgnoreUnknownCharacters];
            NSString *r = d ? [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] : nil;
            return JS_NewString(ctx, (r ?: @"").UTF8String);
        }
        case XRU_B64CONCAT: {
            NSString *a = argc > 0 ? XRJSString(ctx, argv[0]) : @"";
            NSString *b = argc > 1 ? XRJSString(ctx, argv[1]) : @"";
            NSData *da = [[NSData alloc] initWithBase64EncodedString:a ?: @"" options:NSDataBase64DecodingIgnoreUnknownCharacters] ?: [NSData data];
            NSData *db = [[NSData alloc] initWithBase64EncodedString:b ?: @"" options:NSDataBase64DecodingIgnoreUnknownCharacters] ?: [NSData data];
            NSMutableData *m = [da mutableCopy];
            [m appendData:db];
            return JS_NewString(ctx, [[m base64EncodedStringWithOptions:0] UTF8String]);
        }
        case XRU_DATEFMT: {
            NSDate *date = [NSDate date];
            if (argc > 0) {
                double ms = 0;
                if (JS_ToFloat64(ctx, &ms, argv[0]) == 0 && ms > 0) {
                    date = [NSDate dateWithTimeIntervalSince1970:(ms > 1e11 ? ms / 1000.0 : ms)];
                }
            }
            NSDateFormatter *f = [[NSDateFormatter alloc] init];
            f.dateFormat = @"yyyy-MM-dd HH:mm:ss";
            return JS_NewString(ctx, [[f stringFromDate:date] UTF8String]);
        }
        case XRU_DATEDIFF: return JS_NewString(ctx, "0秒");
        case XRU_SERVERTIME:
            return JS_NewFloat64(ctx, (double)(long long)([[NSDate date] timeIntervalSince1970] * 1000.0));
        case XRU_EXTSAVE: {
            NSString *name = argc > 0 ? XRJSString(ctx, argv[0]) : @"";
            NSString *val = argc > 1 ? XRJSString(ctx, argv[1]) : @"";
            if (name && gExtStore) gExtStore[name] = val ?: @"";
            return JS_UNDEFINED;
        }
        case XRU_EXTGET: {
            NSString *name = argc > 0 ? XRJSString(ctx, argv[0]) : @"";
            NSString *v = (name && gExtStore[name]) ? gExtStore[name] : nil;
            return v ? JS_NewString(ctx, v.UTF8String) : JS_NULL;
        }
        case XRU_EXTGETLIST: return JS_NewString(ctx, "");
        case XRU_URLPARAM: return JS_NewString(ctx, "");
        case XRU_LOG: {
            NSMutableArray *parts = [NSMutableArray array];
            for (int i = 0; i < argc; i++) {
                NSString *s = XRJSString(ctx, argv[i]);
                [parts addObject:s ?: @""];
            }
            xr_logfmt([parts componentsJoinedByString:@" "]);
            return JS_UNDEFINED;
        }
        default: return JS_UNDEFINED;
    }
}

static void xr_fn(JSContext *ctx, JSValue obj, const char *name, int magic) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewCFunctionData(ctx, xr_util_cb, 0, magic, 0, NULL));
}

static void xr_str(JSContext *ctx, JSValue obj, const char *name, NSString *val) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewString(ctx, (val ?: @"").UTF8String));
}

static void xr_num(JSContext *ctx, JSValue obj, const char *name, int val) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewInt32(ctx, val));
}

// ---------------------------------------------------------------------------
// global registration (4.0.0 XR JS API surface)
// ---------------------------------------------------------------------------
static void xr_register_globals(JSContext *ctx, NSString *displayName, NSString *tag) {
    JSValue g = JS_GetGlobalObject(ctx);

    xr_str(ctx, g, "displayName", displayName);
    xr_str(ctx, g, "tag", tag);
    xr_str(ctx, g, "hostVersionName", @"");
    JS_SetPropertyStr(ctx, g, "expand", JS_NULL);
    xr_num(ctx, g, "state", 0);
    xr_num(ctx, g, "executeIntervalInt", 2000);
    JS_SetPropertyStr(ctx, g, "lastLocationInfo", JS_NULL);
    JS_SetPropertyStr(ctx, g, "hook", JS_NULL);

    // requestString family
    JS_SetPropertyStr(ctx, g, "requestString", JS_NewCFunctionData(ctx, xr_request_cb, 2, 0, 0, NULL));
    JS_SetPropertyStr(ctx, g, "requestStringNew", JS_NewCFunctionData(ctx, xr_request_cb, 2, 1, 0, NULL));
    JS_SetPropertyStr(ctx, g, "requestStringAll", JS_NewCFunctionData(ctx, xr_request_cb, 2, 2, 0, NULL));
    JS_SetPropertyStr(ctx, g, "requestStringAllNew", JS_NewCFunctionData(ctx, xr_request_cb, 2, 3, 0, NULL));
    JS_SetPropertyStr(ctx, g, "requestStringAllList", JS_NewCFunctionData(ctx, xr_request_cb, 3, 4, 0, NULL));
    xr_fn(ctx, g, "requestRpc", XRU_STUB_NULL);
    xr_fn(ctx, g, "getPreFetchData", XRU_STUB_NULL);
    xr_fn(ctx, g, "getStackTrace", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, g, "startPage", XRU_STUB_NULL);
    xr_fn(ctx, g, "getServerTime", XRU_SERVERTIME);

    // Log
    JSValue logObj = JS_NewObject(ctx);
    const char *logNames[] = {"other", "error", "farm", "forest", "debug", "record", "i", "printStackTrace"};
    for (unsigned i = 0; i < sizeof(logNames) / sizeof(logNames[0]); i++) {
        xr_fn(ctx, logObj, logNames[i], XRU_LOG);
    }
    JS_SetPropertyStr(ctx, g, "Log", logObj);

    // UrlUtils
    JSValue urlUtils = JS_NewObject(ctx);
    xr_fn(ctx, urlUtils, "getUrlParam", XRU_URLPARAM);
    JS_SetPropertyStr(ctx, g, "UrlUtils", urlUtils);

    // HttpSettings (XR cloud endpoints - stubbed for now)
    JSValue hs = JS_NewObject(ctx);
    xr_str(ctx, hs, "TASK_RECORD_PUSH", @"app/task/record/");
    xr_str(ctx, hs, "GET_CONFIG", @"app/task/getConfig/");
    xr_str(ctx, hs, "ADD_CONFIG", @"app/task/addConfig/");
    xr_str(ctx, hs, "ADD_ASSIST_CODE", @"app/task/addAssistCode/");
    xr_str(ctx, hs, "GET_ASSIST_LIST", @"app/task/");
    xr_fn(ctx, hs, "postJson", XRU_STUB_NULL);
    xr_fn(ctx, hs, "postSignedJson", XRU_STUB_NULL);
    xr_fn(ctx, hs, "put", XRU_STUB_NULL);
    xr_fn(ctx, hs, "putSignedJson", XRU_STUB_NULL);
    xr_fn(ctx, hs, "getHttp", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "HttpSettings", hs);

    // TeamOperationCache
    JSValue toc = JS_NewObject(ctx);
    xr_fn(ctx, toc, "get", XRU_STUB_NULL);
    xr_fn(ctx, toc, "put", XRU_STUB_UNDEF);
    xr_fn(ctx, toc, "remove", XRU_STUB_UNDEF);
    JS_SetPropertyStr(ctx, g, "TeamOperationCache", toc);

    // Http
    JSValue http = JS_NewObject(ctx);
    xr_fn(ctx, http, "postForm", XRU_STUB_NULL);
    xr_fn(ctx, http, "post", XRU_STUB_NULL);
    xr_fn(ctx, http, "get", XRU_STUB_NULL);
    xr_fn(ctx, http, "exchange", XRU_STUB_NULL);
    xr_fn(ctx, http, "getBytesBase64", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, http, "postMultipartBase64", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "Http", http);

    // RandomUtil
    JSValue randu = JS_NewObject(ctx);
    xr_fn(ctx, randu, "getRandomString", XRU_RANDSTR);
    xr_fn(ctx, randu, "getRandom", XRU_RANDINT);
    JS_SetPropertyStr(ctx, g, "RandomUtil", randu);

    // Base64
    JSValue b64 = JS_NewObject(ctx);
    xr_fn(ctx, b64, "encodeToString", XRU_B64ENC);
    xr_fn(ctx, b64, "decode", XRU_B64DEC);
    xr_fn(ctx, b64, "concat", XRU_B64CONCAT);
    JS_SetPropertyStr(ctx, g, "Base64", b64);

    // SystemTimer
    JSValue timer = JS_NewObject(ctx);
    xr_fn(ctx, timer, "addTask", XRU_STUB_TRUE);
    JS_SetPropertyStr(ctx, g, "SystemTimer", timer);

    // DateUtil
    JSValue du = JS_NewObject(ctx);
    xr_fn(ctx, du, "formatDate", XRU_DATEFMT);
    xr_fn(ctx, du, "formatBetween", XRU_DATEDIFF);
    JS_SetPropertyStr(ctx, g, "DateUtil", du);

    // BaseHook / baseHook
    JSValue bh = JS_NewObject(ctx);
    xr_fn(ctx, bh, "getFriendName", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, bh, "getUserAction", XRU_STUB_NULL);
    xr_fn(ctx, bh, "getBoolean", XRU_STUB_FALSE);
    xr_fn(ctx, bh, "getList", XRU_STUB_EMPTYARR);
    xr_fn(ctx, bh, "getInt", XRU_STUB_ZERO);
    xr_fn(ctx, bh, "getString", XRU_STUB_NULL);
    xr_fn(ctx, bh, "getFloat", XRU_STUB_ZERO);
    xr_fn(ctx, bh, "getMap", XRU_STUB_NULL);
    xr_fn(ctx, bh, "saveValue", XRU_STUB_UNDEF);
    xr_fn(ctx, bh, "showAction", XRU_STUB_UNDEF);
    xr_str(ctx, bh, "userId", @"");
    xr_str(ctx, bh, "userName", @"");
    JS_SetPropertyStr(ctx, g, "BaseHook", JS_DupValue(ctx, bh));
    JS_SetPropertyStr(ctx, g, "baseHook", bh);

    // Action constants (4.0.0 values)
    JSValue action = JS_NewObject(ctx);
    xr_num(ctx, action, "YD", 7000);
    xr_num(ctx, action, "MYSL", 0);
    xr_num(ctx, action, "QT", 100);
    xr_num(ctx, action, "QT_HY", 1010);
    xr_num(ctx, action, "ZMXY", 6000);
    xr_num(ctx, action, "CONSUME_GOLD", 210000);
    xr_num(ctx, action, "MYZY", 2000);
    xr_num(ctx, action, "SQWZ", 13000);
    xr_num(ctx, action, "HB", 6600);
    xr_num(ctx, action, "MEMBER", 24000);
    xr_num(ctx, action, "NC", 50000);
    xr_num(ctx, action, "FAMILY", 220000);
    xr_num(ctx, action, "HY", 10000);
    xr_num(ctx, action, "HZ", 12000);
    xr_num(ctx, action, "WSYH", 9000);
    xr_num(ctx, action, "SP", 23000);
    xr_num(ctx, action, "MYXC", 4000);
    JS_SetPropertyStr(ctx, g, "Action", action);

    // BaseTaskRpcCall (stubbed)
    JSValue btr = JS_NewObject(ctx);
    xr_fn(ctx, btr, "getUniqueId", XRU_STUB_NULL);
    xr_fn(ctx, btr, "handleType", XRU_STUB_ZERO);
    xr_fn(ctx, btr, "programInvoke", XRU_STUB_NULL);
    xr_fn(ctx, btr, "getAnswer", XRU_STUB_NULL);
    xr_fn(ctx, btr, "assistFriend", XRU_STUB_NULL);
    xr_fn(ctx, btr, "xlightPlugin", XRU_STUB_FALSE);
    xr_fn(ctx, btr, "answerQuestion", XRU_STUB_NULL);
    xr_fn(ctx, btr, "getCollectRpcEntity", XRU_STUB_NULL);
    xr_fn(ctx, btr, "handleErr", XRU_STUB_NULL);
    xr_fn(ctx, btr, "queryHomePage", XRU_STUB_NULL);
    xr_fn(ctx, btr, "signInTrigger", XRU_STUB_NULL);
    xr_fn(ctx, btr, "doTask", XRU_STUB_NULL);
    xr_fn(ctx, btr, "trigger", XRU_STUB_NULL);
    xr_fn(ctx, btr, "gameTask", XRU_STUB_NULL);
    xr_fn(ctx, btr, "gameTaskNew", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "BaseTaskRpcCall", btr);

    // NotificationUtil
    JSValue nu = JS_NewObject(ctx);
    xr_fn(ctx, nu, "notify", XRU_STUB_UNDEF);
    JS_SetPropertyStr(ctx, g, "NotificationUtil", nu);

    // Statistics
    JSValue st = JS_NewObject(ctx);
    xr_fn(ctx, st, "save", XRU_STUB_UNDEF);
    xr_fn(ctx, st, "getTodayList", XRU_STUB_EMPTYARR);
    JS_SetPropertyStr(ctx, g, "Statistics", st);

    // TaskRecord
    JSValue tr = JS_NewObject(ctx);
    xr_fn(ctx, tr, "save", XRU_STUB_UNDEF);
    xr_fn(ctx, tr, "hasToday", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "getToday", XRU_STUB_NULL);
    xr_fn(ctx, tr, "getTodays", XRU_STUB_EMPTYARR);
    xr_fn(ctx, tr, "hasMonth", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "hasWeek", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "hasEvery12Hours", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "hasEvery3Hours", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "hasIntervalHours", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "hasTodayCount", XRU_STUB_FALSE);
    xr_fn(ctx, tr, "getLast", XRU_STUB_NULL);
    xr_fn(ctx, tr, "getLastExpand", XRU_STUB_NULL);
    xr_fn(ctx, tr, "has", XRU_STUB_FALSE);
    JS_SetPropertyStr(ctx, g, "TaskRecord", tr);

    // Extensions
    JSValue ext = JS_NewObject(ctx);
    xr_fn(ctx, ext, "save", XRU_EXTSAVE);
    xr_fn(ctx, ext, "getList", XRU_EXTGETLIST);
    xr_fn(ctx, ext, "getTaskList", XRU_STUB_NULL);
    xr_fn(ctx, ext, "getByName", XRU_EXTGET);
    xr_fn(ctx, ext, "getByNames", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "Extensions", ext);

    // RuntimeInfo
    JSValue ri = JS_NewObject(ctx);
    xr_fn(ctx, ri, "has", XRU_STUB_FALSE);
    xr_fn(ctx, ri, "save", XRU_STUB_UNDEF);
    JS_SetPropertyStr(ctx, g, "RuntimeInfo", ri);

    // Friend
    JSValue fr = JS_NewObject(ctx);
    xr_fn(ctx, fr, "getListByUserId", XRU_STUB_NULL);
    xr_fn(ctx, fr, "addFriendAll", XRU_STUB_NULL);
    xr_fn(ctx, fr, "addFriend", XRU_STUB_NULL);
    xr_fn(ctx, fr, "addFriend1", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "Friend", fr);

    // Debug
    JSValue dbg = JS_NewObject(ctx);
    xr_fn(ctx, dbg, "callServiceMethod", XRU_STUB_NULL);
    xr_fn(ctx, dbg, "callStaticMethod", XRU_STUB_NULL);
    xr_fn(ctx, dbg, "callMethod", XRU_STUB_NULL);
    xr_fn(ctx, dbg, "getAlipayMiniMark", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, dbg, "getAuthCode", XRU_STUB_NULL);
    xr_str(ctx, dbg, "userAgent", @"XRadiantPort-iOS");
    JS_SetPropertyStr(ctx, g, "Debug", dbg);

    // Bridge
    JSValue br = JS_NewObject(ctx);
    xr_fn(ctx, br, "getSecurityBodyWua", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, br, "getAppToken", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, br, "getClientInfo", XRU_STUB_NULL);
    xr_fn(ctx, br, "tradePay", XRU_STUB_NULL);
    xr_fn(ctx, br, "aliAutoLoginHavana", XRU_STUB_NULL);
    xr_fn(ctx, br, "renewIdlefishSession", XRU_STUB_NULL);
    xr_fn(ctx, br, "getAlipayMiniMark", XRU_STUB_EMPTYSTR);
    xr_fn(ctx, br, "getAuthCode", XRU_STUB_NULL);
    xr_str(ctx, br, "userAgent", @"XRadiantPort-iOS");
    JS_SetPropertyStr(ctx, g, "Bridge", br);

    // Mtop
    JSValue mtop = JS_NewObject(ctx);
    xr_fn(ctx, mtop, "request", XRU_STUB_NULL);
    xr_fn(ctx, mtop, "__requestStructured", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "Mtop", mtop);

    // VerifyIdentity
    JSValue vi = JS_NewObject(ctx);
    xr_fn(ctx, vi, "getEnvData", XRU_STUB_NULL);
    xr_fn(ctx, vi, "verify", XRU_STUB_TRUE);
    JS_SetPropertyStr(ctx, g, "VerifyIdentity", vi);

    // CryptoUtil / OtherUser / ai chat bridge (stubs)
    JSValue cu = JS_NewObject(ctx);
    xr_fn(ctx, cu, "openSslEncrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "openSslDecrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "aesCbcEncrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "aesCbcDecrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "lwEncrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "lwDecrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "gameDesGzipEncrypt", XRU_STUB_NULL);
    xr_fn(ctx, cu, "gameDesGzipDecrypt", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "CryptoUtil", cu);

    JS_SetPropertyStr(ctx, g, "OtherUser", JS_NewObject(ctx));

    JSValue ai = JS_NewObject(ctx);
    xr_fn(ctx, ai, "invoke", XRU_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "__xradiantAiChatNative", ai);

    JS_FreeValue(ctx, g);
}

// Bootstrap JS: same safeImport/safeRun helpers XRadiant injects before every script run.
static const char kXRBootstrap[] =
    "'use strict';"
    "globalThis.safeImport=async function(b,c={}){try{await (new Function(\"p\",\"return import(p)\"))(b);"
    "if(globalThis[b]!==void 0){const a=globalThis[b];try{delete globalThis[b]}catch(d){globalThis[b]=void 0}return a}return c}"
    "catch(a){return c}};"
    "globalThis.safeRun=function(b,c=null){try{return b()}catch(a){if(a.message===\"1009\")throw a;"
    "try{Log.printStackTrace(`${a.name} ${a.message}\\n${a.stack}`)}catch(e){};return c}};";

// ---------------------------------------------------------------------------
@implementation XRJSEngine {
    dispatch_queue_t _queue;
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
    }
    return self;
}

- (void)runBytecode:(NSData *)bytecode
           fileName:(NSString *)fileName
        displayName:(nullable NSString *)displayName
                tag:(nullable NSString *)tag
         completion:(XRJSEngineCompletion)completion {
    NSData *bc = [bytecode copy];
    NSString *fn = [fileName copy];
    NSString *dn = [displayName copy];
    NSString *tg = [tag copy];
    dispatch_async(_queue, ^{
        NSMutableString *logbuf = [[NSMutableString alloc] init];
        gLogBuf = logbuf;
        gExtStore = [NSMutableDictionary dictionary];
        NSString *errText = nil;

        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        gRT = rt;
        gCtx = ctx;
        if (!rt || !ctx) {
            errText = @"quickjs runtime alloc failed";
        } else {
            @try {
                JS_SetMaxStackSize(rt, 4 * 1024 * 1024);
                xr_register_globals(ctx, dn, tg);

                JSValue b = JS_Eval(ctx, kXRBootstrap, strlen(kXRBootstrap), "<xr-bootstrap>", JS_EVAL_TYPE_GLOBAL);
                if (JS_IsException(b)) {
                    errText = XRExceptionText(ctx);
                }
                JS_FreeValue(ctx, b);

                if (!errText) {
                    JSValue obj = JS_ReadObject(ctx, (const uint8_t *)bc.bytes, bc.length,
                                                JS_READ_OBJ_BYTECODE | JS_READ_OBJ_REFERENCE);
                    if (JS_IsException(obj)) {
                        errText = XRExceptionText(ctx);
                    } else if (JS_ResolveModule(ctx, obj) != 0) {
                        errText = XRExceptionText(ctx);
                        JS_FreeValue(ctx, obj);
                    } else {
                        JSValue val = JS_EvalFunction(ctx, obj);
                        if (JS_IsException(val)) {
                            errText = XRExceptionText(ctx);
                        } else {
                            JSContext *ctx1 = NULL;
                            int r = 0;
                            for (;;) {
                                r = JS_ExecutePendingJob(rt, &ctx1);
                                if (r <= 0) break;
                            }
                            if (r < 0) errText = XRExceptionText(ctx);
                        }
                        JS_FreeValue(ctx, val);
                    }
                }
            } @catch (NSException *e) {
                errText = [e description];
            }
        }

        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        gRT = NULL;
        gCtx = NULL;
        NSString *logOut = [gLogBuf copy];
        gLogBuf = nil;
        gExtStore = nil;

        NSString *err = errText;
        dispatch_async(dispatch_get_main_queue(), ^{
            if (completion) completion(err == nil, err, logOut);
        });
        (void)fn;
    });
}

@end
