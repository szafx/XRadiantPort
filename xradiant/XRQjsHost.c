//
//  XRQjsHost.c
//  XRadiantPort — portable host for the XRadiant cloud JS runtime (QuickJS bytecode).
//
//  Implements the XRadiant 4.0.0 JS API surface (requestString family, Log, BaseHook,
//  TaskRecord, Extensions, Statistics, RuntimeInfo, Http, Mtop, SystemTimer, ...) on top
//  of the platform callbacks in XRHostOps. Pure C so the same code is used by the iOS
//  dylib and the Windows test host.
//

#include "XRQjsHost.h"
#include "quickjs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <stdint.h>
#include <ctype.h>
#include <time.h>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  define XR_SLEEP_MS(ms) Sleep((DWORD)(ms))
#else
#  include <unistd.h>
#  include <sys/time.h>
#  define XR_SLEEP_MS(ms) do { if ((ms) > 0) usleep((useconds_t)((ms) * 1000)); } while (0)
#endif

/* ========================================================================= */
/* small utilities                                                           */
/* ========================================================================= */

static char *xs_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static char *xs_asprintf(const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (buf) vsnprintf(buf, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return buf;
}

static long long xr_now_ms(void) {
#if defined(_WIN32)
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned long long t = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (long long)((t - 116444736000000000ULL) / 10000ULL);
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000LL;
#endif
}

static unsigned int xr_rand32(void) {
#if defined(_WIN32)
    static int seeded = 0;
    if (!seeded) { srand((unsigned)(xr_now_ms() & 0xffffffff)); seeded = 1; }
    return ((unsigned)rand() << 15) ^ (unsigned)rand();
#else
    return (unsigned)arc4random();
#endif
}

/* ========================================================================= */
/* MD5 (RFC 1321)                                                            */
/* ========================================================================= */

static void xr_md5(const unsigned char *data, size_t len, unsigned char out[16]) {
    static const uint32_t K[64] = {
        0xd76aa478U,0xe8c7b756U,0x242070dbU,0xc1bdceeeU,0xf57c0fafU,0x4787c62aU,0xa8304613U,0xfd469501U,
        0x698098d8U,0x8b44f7afU,0xffff5bb1U,0x895cd7beU,0x6b901122U,0xfd987193U,0xa679438eU,0x49b40821U,
        0xf61e2562U,0xc040b340U,0x265e5a51U,0xe9b6c7aaU,0xd62f105dU,0x02441453U,0xd8a1e681U,0xe7d3fbc8U,
        0x21e1cde6U,0xc33707d6U,0xf4d50d87U,0x455a14edU,0xa9e3e905U,0xfcefa3f8U,0x676f02d9U,0x8d2a4c8aU,
        0xfffa3942U,0x8771f681U,0x6d9d6122U,0xfde5380cU,0xa4beea44U,0x4bdecfa9U,0xf6bb4b60U,0xbebfbc70U,
        0x289b7ec6U,0xeaa127faU,0xd4ef3085U,0x04881d05U,0xd9d4d039U,0xe6db99e5U,0x1fa27cf8U,0xc4ac5665U,
        0xf4292244U,0x432aff97U,0xab9423a7U,0xfc93a039U,0x655b59c3U,0x8f0ccc92U,0xffeff47dU,0x85845dd1U,
        0x6fa87e4fU,0xfe2ce6e0U,0xa3014314U,0x4e0811a1U,0xf7537e82U,0xbd3af235U,0x2ad7d2bbU,0xeb86d391U
    };
    static const int S[64] = {
        7,12,17,22, 7,12,17,22, 7,12,17,22, 7,12,17,22,
        5, 9,14,20, 5, 9,14,20, 5, 9,14,20, 5, 9,14,20,
        4,11,16,23, 4,11,16,23, 4,11,16,23, 4,11,16,23,
        6,10,15,21, 6,10,15,21, 6,10,15,21, 6,10,15,21
    };
    uint32_t a0 = 0x67452301U, b0 = 0xefcdab89U, c0 = 0x98badcfeU, d0 = 0x10325476U;
    size_t padded = ((len + 8) / 64 + 1) * 64;
    unsigned char *msg = (unsigned char *)calloc(1, padded);
    if (!msg) return;
    if (len) memcpy(msg, data, len);
    msg[len] = 0x80;
    uint64_t bits = (uint64_t)len * 8ULL;
    for (int i = 0; i < 8; i++) msg[padded - 8 + i] = (unsigned char)((bits >> (8 * i)) & 0xff);
    for (size_t off = 0; off < padded; off += 64) {
        uint32_t M[16];
        for (int i = 0; i < 16; i++) {
            M[i] = (uint32_t)msg[off + 4 * i]
                 | ((uint32_t)msg[off + 4 * i + 1] << 8)
                 | ((uint32_t)msg[off + 4 * i + 2] << 16)
                 | ((uint32_t)msg[off + 4 * i + 3] << 24);
        }
        uint32_t A = a0, B = b0, C = c0, D = d0;
        for (int i = 0; i < 64; i++) {
            uint32_t F; int g;
            if (i < 16)      { F = (B & C) | (~B & D); g = i; }
            else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
            else if (i < 48) { F = B ^ C ^ D;          g = (3 * i + 5) % 16; }
            else             { F = C ^ (B | ~D);       g = (7 * i) % 16; }
            F = F + A + K[i] + M[g];
            int s = S[i];
            F = (F << s) | (F >> (32 - s));
            uint32_t oldD = D;
            D = C; C = B; A = oldD;
            B = B + F;
        }
        a0 += A; b0 += B; c0 += C; d0 += D;
    }
    free(msg);
    uint32_t vals[4] = { a0, b0, c0, d0 };
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            out[i * 4 + j] = (unsigned char)((vals[i] >> (8 * j)) & 0xff);
}

static void xr_md5_hex(const unsigned char *data, size_t len, char out[33]) {
    unsigned char d[16];
    xr_md5(data, len, d);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        out[i * 2] = hex[d[i] >> 4];
        out[i * 2 + 1] = hex[d[i] & 15];
    }
    out[32] = 0;
}

/* ========================================================================= */
/* Base64                                                                    */
/* ========================================================================= */

static const char xr_b64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *xr_b64_encode(const unsigned char *in, size_t len) {
    size_t outlen = ((len + 2) / 3) * 4;
    char *out = (char *)malloc(outlen + 1);
    if (!out) return NULL;
    size_t i = 0, o = 0;
    while (i < len) {
        uint32_t a = in[i++];
        uint32_t b = (i < len) ? in[i++] : 0;
        uint32_t c = (i < len) ? in[i++] : 0;
        uint32_t triple = (a << 16) | (b << 8) | c;
        out[o++] = xr_b64_chars[(triple >> 18) & 63];
        out[o++] = xr_b64_chars[(triple >> 12) & 63];
        out[o++] = xr_b64_chars[(triple >> 6) & 63];
        out[o++] = xr_b64_chars[triple & 63];
    }
    /* fix padding: redo simpler by counting leftover */
    if (len % 3 == 1) { out[outlen - 2] = '='; out[outlen - 1] = '='; }
    else if (len % 3 == 2) { out[outlen - 1] = '='; }
    out[outlen] = 0;
    return out;
}

static int xr_b64_val(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static unsigned char *xr_b64_decode(const char *s, size_t *outlen) {
    if (!s) { *outlen = 0; return (unsigned char *)calloc(1, 1); }
    size_t n = strlen(s);
    unsigned char *out = (unsigned char *)malloc(n / 4 * 3 + 4);
    if (!out) { *outlen = 0; return NULL; }
    size_t o = 0;
    uint32_t acc = 0; int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)s[i];
        if (c == '=' ) break;
        int v = xr_b64_val(c);
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (unsigned char)((acc >> bits) & 0xff);
        }
    }
    *outlen = o;
    return out;
}

/* ========================================================================= */
/* run context                                                               */
/* ========================================================================= */

typedef struct XRRun {
    const XRHostOps *ops;
    const XRModuleBlob *mods;
    int nmods;
    int intervalMs;
    JSRuntime *rt;
    JSContext *ctx;
} XRRun;

static XRRun *g_run = NULL;

#define OPS  (g_run->ops)
#define HOPS (g_run->ops->ud)

static void xr_log(const char *s) {
    if (!s) return;
    if (g_run && g_run->ops && g_run->ops->log) g_run->ops->log(g_run->ops->ud, s);
}

static void xr_logf(const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (buf) {
        vsnprintf(buf, (size_t)n + 1, fmt, ap2);
        xr_log(buf);
        free(buf);
    }
    va_end(ap2);
}

static char *xr_exception_text(JSContext *ctx) {
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);
    char *out = NULL;
    if (s) {
        JSValue st = JS_GetPropertyStr(ctx, e, "stack");
        const char *stk = JS_ToCString(ctx, st);
        if (stk && *stk) out = xs_asprintf("%s\n%s", s ? s : "", stk);
        else out = xs_strdup(s ? s : "");
        if (stk) JS_FreeCString(ctx, stk);
        JS_FreeValue(ctx, st);
        JS_FreeCString(ctx, s);
    } else {
        out = xs_strdup("unknown JS exception");
    }
    JS_FreeValue(ctx, e);
    return out ? out : xs_strdup("unknown JS exception");
}

/* JS value helpers -------------------------------------------------------- */

static char *xrc_to_str(JSContext *ctx, JSValueConst v) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return NULL;
    const char *s = JS_ToCString(ctx, v);
    if (!s) { JS_FreeValue(ctx, JS_GetException(ctx)); return NULL; }
    char *r = xs_strdup(s);
    JS_FreeCString(ctx, s);
    return r;
}

static char *xrc_to_json(JSContext *ctx, JSValueConst v) {
    JSValue j = JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsException(j) || JS_IsUndefined(j)) {
        if (JS_IsException(j)) JS_FreeValue(ctx, JS_GetException(ctx));
        return NULL;
    }
    const char *s = JS_ToCString(ctx, j);
    char *r = s ? xs_strdup(s) : NULL;
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, j);
    return r;
}

static JSValue xrc_parse_json(JSContext *ctx, const char *text) {
    if (!text) return JS_NULL;
    JSValue v = JS_ParseJSON(ctx, text, strlen(text), "<xr-json>");
    if (JS_IsException(v)) { JS_FreeValue(ctx, JS_GetException(ctx)); return JS_NULL; }
    return v;
}

static int xrc_is_truthy(JSContext *ctx, JSValueConst v) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return 0;
    if (JS_IsBool(v)) return JS_ToBool(ctx, v);
    if (JS_IsNumber(v)) { double d = 0; JS_ToFloat64(ctx, &d, v); return d != 0; }
    if (JS_IsString(v)) {
        const char *s = JS_ToCString(ctx, v);
        int t = s && (strcmp(s, "true") == 0 || strcmp(s, "1") == 0);
        if (s) JS_FreeCString(ctx, s);
        return t;
    }
    return 0;
}

static double xrc_get_num(JSContext *ctx, JSValueConst obj, const char *key) {
    if (!JS_IsObject(obj)) return 0;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    double d = 0;
    JS_ToFloat64(ctx, &d, v);
    JS_FreeValue(ctx, v);
    return d;
}

static char *xrc_get_str(JSContext *ctx, JSValueConst obj, const char *key) {
    if (!JS_IsObject(obj)) return NULL;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    char *s = xrc_to_str(ctx, v);
    JS_FreeValue(ctx, v);
    return s;
}

/* ========================================================================= */
/* API magic ids                                                             */
/* ========================================================================= */

enum {
    M_STUB_NULL = 0,
    M_STUB_UNDEF,
    M_STUB_TRUE,
    M_STUB_FALSE,
    M_STUB_EMPTYSTR,
    M_STUB_EMPTYARR,
    M_STUB_ZERO,

    M_SLEEP,
    M_UUID,
    M_MD5ENC,
    M_SERVERTIME,
    M_STACKTRACE,
    M_STARTPAGE,

    M_REQ_STRING,
    M_REQ_STRING_NEW,
    M_REQ_STRING_ALL,
    M_REQ_STRING_ALL_NEW,
    M_REQ_STRING_ALL_LIST,

    M_LOG,
    M_URLPARAM,
    M_B64_ENC, M_B64_DEC, M_B64_CONCAT,
    M_RANDSTR, M_RANDINT,
    M_DATEFMT, M_DATEBETWEEN,
    M_SYSADDTASK,

    M_TOC_GET, M_TOC_PUT, M_TOC_REMOVE,

    M_HTTP_GET, M_HTTP_POST, M_HTTP_POSTFORM, M_HTTP_EXCHANGE, M_HTTP_BYTESB64, M_HTTP_MULTIPART,

    M_HOOK_GETBOOL, M_HOOK_GETINT, M_HOOK_GETSTR, M_HOOK_GETFLOAT,
    M_HOOK_GETLIST, M_HOOK_GETMAP, M_HOOK_SAVEVALUE,
    M_HOOK_GETUSERACTION, M_HOOK_GETFRIENDNAME,

    M_TR_SAVE, M_TR_HASTODAY, M_TR_GETTODAY, M_TR_GETTODAYS,
    M_TR_HASMONTH, M_TR_HASWEEK, M_TR_HAS12H, M_TR_HAS3H,
    M_TR_HASINTERVAL, M_TR_HASTODAYCOUNT, M_TR_GETLAST, M_TR_GETLASTEXPAND, M_TR_HAS,

    M_EXT_SAVE, M_EXT_GETLIST, M_EXT_GETTASKLIST, M_EXT_GETBYNAME, M_EXT_GETBYNAMES,

    M_RT_HAS, M_RT_SAVE,

    M_STAT_SAVE, M_STAT_GETTODAYLIST,

    M_NOTIFY,

    M_DEBUG_AUTHCODE,
    M_BTR_GETUNIQUEID,
    M_MTOP_STRUCTURED,
    M_OTHERUSER_SAVE, M_OTHERUSER_COUNT,
    M_CRYPTO_STUB
};

/* ========================================================================= */
/* requestString family                                                      */
/* ========================================================================= */

static char *xr_data_text(JSContext *ctx, JSValueConst v, int wrap) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return xs_strdup(wrap ? "[{}]" : "");
    if (JS_IsString(v)) {
        char *s = xrc_to_str(ctx, v);
        if (!s) return xs_strdup(wrap ? "[{}]" : "");
        if (!wrap) return s;
        char *out = xs_asprintf("[{%s}]", s);
        free(s);
        return out;
    }
    char *j = xrc_to_json(ctx, v);
    if (j) return j;
    return xs_strdup(wrap ? "[{}]" : "");
}

static JSValue xr_do_rpc_call(JSContext *ctx, const char *op, const char *dataText, int strict) {
    if (!OPS || !OPS->rpc) return JS_NULL;
    char *resp = OPS->rpc(HOPS, op, dataText ? dataText : "");
    if (!resp) return JS_NULL;
    JSValue v = xrc_parse_json(ctx, resp);
    free(resp);
    if (!strict) return v;
    int ok = 0;
    if (JS_IsObject(v)) {
        JSValue s = JS_GetPropertyStr(ctx, v, "success");
        ok = xrc_is_truthy(ctx, s);
        JS_FreeValue(ctx, s);
    }
    if (!ok) { JS_FreeValue(ctx, v); return JS_NULL; }
    return v;
}

static JSValue xr_cb_request(JSContext *ctx, int argc, JSValueConst *argv, int magic) {
    if (argc < 1) return JS_NULL;
    char *op = xrc_to_str(ctx, argv[0]);
    if (!op) return JS_NULL;

    if (magic == M_REQ_STRING_ALL_LIST) {
        JSValue arr = (argc > 1) ? argv[1] : JS_UNDEFINED;
        uint32_t n = 0;
        if (JS_IsObject(arr)) {
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv);
            JS_FreeValue(ctx, lv);
        }
        if (n > 200) n = 200;
        JSValue out = JS_NewArray(ctx);
        for (uint32_t i = 0; i < n; i++) {
            JSValue item = JS_GetPropertyUint32(ctx, arr, i);
            char *dt = xr_data_text(ctx, item, 1);
            JS_FreeValue(ctx, item);
            JSValue r = xr_do_rpc_call(ctx, op, dt, 0);
            free(dt);
            JS_SetPropertyUint32(ctx, out, i, r);
        }
        free(op);
        return out;
    }

    int wrap = (magic == M_REQ_STRING || magic == M_REQ_STRING_ALL);
    int strict = (magic == M_REQ_STRING || magic == M_REQ_STRING_NEW);

    char *dataText;
    if (argc > 1) dataText = xr_data_text(ctx, argv[1], wrap);
    else dataText = xs_strdup(wrap ? "[{}]" : "");

    double ms = (double)g_run->intervalMs;
    if (argc > 2) {
        double d = 0;
        if (JS_ToFloat64(ctx, &d, argv[2]) == 0 && d >= 0 && d < 1e7) ms = d;
    }

    JSValue r = xr_do_rpc_call(ctx, op, dataText, strict);
    free(op);
    free(dataText);

    if (ms > 0) {
        if (ms > 60000) ms = 60000;
        XR_SLEEP_MS(ms);
    }
    return r;
}

/* ========================================================================= */
/* Time helpers for TaskRecord / DateUtil                                    */
/* ========================================================================= */

typedef struct XRTimeParts {
    int year, mon, day, hour, minute, second, wday; /* mon: 0-11, wday: 0=Sun */
    long long ms;
} XRTimeParts;

static void xr_local_parts(long long ms, XRTimeParts *p) {
    time_t t = (time_t)(ms / 1000);
    struct tm tmv;
#if defined(_WIN32)
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    p->year = tmv.tm_year + 1900;
    p->mon = tmv.tm_mon;
    p->day = tmv.tm_mday;
    p->hour = tmv.tm_hour;
    p->minute = tmv.tm_min;
    p->second = tmv.tm_sec;
    p->wday = tmv.tm_wday;
    p->ms = ms;
}

static long long xr_local_epoch_ms(int year, int mon, int day, int hour, int minute, int second) {
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = year - 1900;
    tmv.tm_mon = mon;
    tmv.tm_mday = day;
    tmv.tm_hour = hour;
    tmv.tm_min = minute;
    tmv.tm_sec = second;
    tmv.tm_isdst = -1;
    time_t t = mktime(&tmv);
    return (long long)t * 1000LL;
}

/* today window [start, end) in local time */
static void xr_today_window(long long now, long long *start, long long *end) {
    XRTimeParts p;
    xr_local_parts(now, &p);
    long long s = xr_local_epoch_ms(p.year, p.mon, p.day, 0, 0, 0);
    *start = s;
    *end = s + 24LL * 3600 * 1000;
}

/* current week window: Monday 00:00 -> +7d */
static void xr_week_window(long long now, long long *start, long long *end) {
    XRTimeParts p;
    xr_local_parts(now, &p);
    int daysSinceMon = (p.wday + 6) % 7;
    long long s = xr_local_epoch_ms(p.year, p.mon, p.day - daysSinceMon, 0, 0, 0);
    *start = s;
    *end = s + 7LL * 24 * 3600 * 1000;
}

static void xr_month_window(long long now, long long *start, long long *end) {
    XRTimeParts p;
    xr_local_parts(now, &p);
    long long s = xr_local_epoch_ms(p.year, p.mon, 1, 0, 0, 0);
    int ny = p.year, nm = p.mon + 1;
    if (nm > 11) { nm = 0; ny += 1; }
    long long e = xr_local_epoch_ms(ny, nm, 1, 0, 0, 0);
    *start = s;
    *end = e;
}

/* aligned window: floor(now to multiple of `hours` wall-clock hour), [s, s+hours) */
static void xr_aligned_window(long long now, int hours, long long *start, long long *end) {
    XRTimeParts p;
    xr_local_parts(now, &p);
    if (hours <= 0) hours = 24;
    int sH = (p.hour / hours) * hours;
    int sY = p.year, sM = p.mon, sD = p.day;
    /* keep hour within the day (0..24) */
    if (sH >= 24) sH = 24 - hours;
    long long s = xr_local_epoch_ms(sY, sM, sD, sH, 0, 0);
    *start = s;
    *end = s + (long long)hours * 3600LL * 1000LL;
}

/* ========================================================================= */
/* TaskRecord storage                                                        */
/* ========================================================================= */

/* record fields: id (num), name, userId, expand, state (num), description,
   completionTime (num ms), host (string)                                   */

static JSValue xr_tr_load(JSContext *ctx) {
    JSValue arr = JS_NULL;
    char *s = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.taskrecord", "list") : NULL;
    if (s) {
        arr = xrc_parse_json(ctx, s);
        free(s);
    }
    if (!JS_IsObject(arr) || !JS_IsArray(ctx, arr)) {
        JS_FreeValue(ctx, arr);
        arr = JS_NewArray(ctx);
    }
    return arr;
}

static void xr_tr_store(JSContext *ctx, JSValueConst arr) {
    if (!OPS || !OPS->kvSet) return;
    char *s = xrc_to_json(ctx, arr);
    if (s) { OPS->kvSet(HOPS, "xr.taskrecord", "list", s); free(s); }
}

static int xr_tr_match(JSContext *ctx, JSValueConst rec, const char *name, const char *userId, const char *key) {
    char *n = xrc_get_str(ctx, rec, "name");
    char *u = xrc_get_str(ctx, rec, "userId");
    char *e = xrc_get_str(ctx, rec, "expand");
    int ok = 1;
    if (name && (!n || strcmp(n, name) != 0)) ok = 0;
    if (ok && userId && (!u || strcmp(u, userId) != 0)) ok = 0;
    if (ok && key && (!e || strcmp(e, key) != 0)) ok = 0;
    free(n); free(u); free(e);
    return ok;
}

static int xr_tr_in_window(JSContext *ctx, JSValueConst rec, long long start, long long end) {
    long long t = (long long)xrc_get_num(ctx, rec, "completionTime");
    return t >= start && t < end;
}

/* 0=not found, 1=found (dup value returned in *out) */
static int xr_tr_find_today(JSContext *ctx, JSValueConst arr, const char *name, const char *userId, const char *key, JSValue *out) {
    long long now = xr_now_ms(), ws, we;
    xr_today_window(now, &ws, &we);
    uint32_t n = 0;
    JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
    JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
    for (uint32_t i = n; i > 0; i--) { /* latest first */
        JSValue rec = JS_GetPropertyUint32(ctx, arr, i - 1);
        if (xr_tr_match(ctx, rec, name, userId, key) && xr_tr_in_window(ctx, rec, ws, we)) {
            if (out) *out = rec; else JS_FreeValue(ctx, rec);
            return 1;
        }
        JS_FreeValue(ctx, rec);
    }
    return 0;
}

static int xr_tr_has_window(JSContext *ctx, JSValueConst arr, const char *name, const char *userId, const char *key,
                            long long ws, long long we) {
    uint32_t n = 0;
    JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
    JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
    for (uint32_t i = n; i > 0; i--) {
        JSValue rec = JS_GetPropertyUint32(ctx, arr, i - 1);
        int ok = xr_tr_match(ctx, rec, name, userId, key) && xr_tr_in_window(ctx, rec, ws, we);
        JS_FreeValue(ctx, rec);
        if (ok) return 1;
    }
    return 0;
}

/* ========================================================================= */
/* DateUtil.formatDate                                                       */
/* ========================================================================= */

/* convert a Java SimpleDateFormat pattern to strftime format (subset) */
static char *xr_java_fmt_to_strftime(const char *pat) {
    size_t cap = strlen(pat) * 4 + 16;
    char *out = (char *)malloc(cap);
    size_t o = 0;
    if (!out) return NULL;
    int inQuote = 0;
    for (size_t i = 0; pat[i] && o + 8 < cap; i++) {
        char c = pat[i];
        if (c == '\'') { inQuote = !inQuote; continue; }
        if (inQuote) { out[o++] = c; continue; }
        if (c == 'y' && pat[i+1] == 'y' && pat[i+2] == 'y' && pat[i+3] == 'y') { memcpy(out + o, "%Y", 2); o += 2; i += 3; }
        else if (c == 'y' && pat[i+1] == 'y') { memcpy(out + o, "%y", 2); o += 2; i += 1; }
        else if (c == 'M' && pat[i+1] == 'M') { memcpy(out + o, "%m", 2); o += 2; i += 1; }
        else if (c == 'd' && pat[i+1] == 'd') { memcpy(out + o, "%d", 2); o += 2; i += 1; }
        else if (c == 'H' && pat[i+1] == 'H') { memcpy(out + o, "%H", 2); o += 2; i += 1; }
        else if (c == 'h' && pat[i+1] == 'h') { memcpy(out + o, "%I", 2); o += 2; i += 1; }
        else if (c == 'm' && pat[i+1] == 'm') { memcpy(out + o, "%M", 2); o += 2; i += 1; }
        else if (c == 's' && pat[i+1] == 's') { memcpy(out + o, "%S", 2); o += 2; i += 1; }
        else if (c == 'S' && pat[i+1] == 'S' && pat[i+2] == 'S') { memcpy(out + o, "%L", 2); o += 2; i += 2; }
        else if (c == 'a' || c == 'E' || c == 'u' || c == 'D') { /* skip locale-ish tokens */
            while (pat[i+1] == c) i++;
            continue;
        }
        else if (c == '%') { out[o++] = '%'; out[o++] = '%'; }
        else { out[o++] = c; }
    }
    out[o] = 0;
    return out;
}

/* ========================================================================= */
/* Http helpers                                                              */
/* ========================================================================= */

static char *xr_http_do(JSContext *ctx, const char *method, const char *url,
                        const char *body, const char *headersJson,
                        long *outStatus, char **outHeaders, char **outCookies) {
    if (!OPS || !OPS->http) return NULL;
    return OPS->http(HOPS, method, url, body, headersJson, outStatus, outHeaders, outCookies);
}

/* Convert flat JSON object text {"a":"b","c":1} -> URL query "a=b&c=1" (URL-encoded).
   Returns malloc'd string (possibly empty) or NULL. */
static char *xr_json_obj_to_query(JSContext *ctx, const char *jsonText) {
    static const char src[] =
        "(function(s){try{var o=JSON.parse(s);if(!o||typeof o!=='object')return '';"
        "return Object.keys(o).map(function(k){var v=o[k];"
        "if(v==null)v='';else if(typeof v==='object')v=JSON.stringify(v);else v=String(v);"
        "return encodeURIComponent(k)+'='+encodeURIComponent(v)}).join('&')}catch(e){return ''}})";
    JSValue fn = JS_Eval(ctx, src, sizeof(src) - 1, "<xr-query>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(fn)) { JS_FreeValue(ctx, JS_GetException(ctx)); return NULL; }
    JSValue arg = JS_NewString(ctx, jsonText);
    JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 1, &arg);
    char *out = NULL;
    if (!JS_IsException(r)) out = xrc_to_str(ctx, r);
    else JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, r);
    JS_FreeValue(ctx, fn);
    return out;
}

/* str join of argv[0..argc-1] separated by " " */
static char *xr_join_args(JSContext *ctx, int argc, JSValueConst *argv) {
    size_t cap = 64, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    buf[0] = 0;
    for (int i = 0; i < argc; i++) {
        char *s = xrc_to_str(ctx, argv[i]);
        if (!s) continue;
        size_t sl = strlen(s);
        if (len + sl + 2 > cap) {
            cap = (len + sl + 2) * 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) { free(s); break; }
            buf = nb;
        }
        if (len) buf[len++] = ' ';
        memcpy(buf + len, s, sl);
        len += sl; buf[len] = 0;
        free(s);
    }
    return buf;
}

/* ========================================================================= */
/* The big callback                                                          */
/* ========================================================================= */

static JSValue xr_cb(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data) {
    (void)this_val; (void)func_data;

    switch (magic) {
        case M_STUB_NULL: return JS_NULL;
        case M_STUB_UNDEF: return JS_UNDEFINED;
        case M_STUB_TRUE: return JS_TRUE;
        case M_STUB_FALSE: return JS_FALSE;
        case M_STUB_EMPTYSTR: return JS_NewString(ctx, "");
        case M_STUB_EMPTYARR: return JS_NewArray(ctx);
        case M_STUB_ZERO: return JS_NewInt32(ctx, 0);

        case M_SLEEP: {
            double ms = 0;
            if (argc > 0) JS_ToFloat64(ctx, &ms, argv[0]);
            if (ms > 0) {
                if (ms > 60000) ms = 60000;
                XR_SLEEP_MS(ms);
            }
            return JS_TRUE;
        }
        case M_UUID: {
            unsigned char b[16];
            unsigned r1 = xr_rand32(), r2 = xr_rand32(), r3 = xr_rand32(), r4 = xr_rand32();
            memcpy(b, &r1, 4); memcpy(b + 4, &r2, 4); memcpy(b + 8, &r3, 4); memcpy(b + 12, &r4, 4);
            b[6] = (b[6] & 0x0f) | 0x40;
            b[8] = (b[8] & 0x3f) | 0x80;
            char out[37];
            snprintf(out, sizeof(out),
                     "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                     b[0],b[1],b[2],b[3], b[4],b[5], b[6],b[7], b[8],b[9], b[10],b[11],b[12],b[13],b[14],b[15]);
            return JS_NewString(ctx, out);
        }
        case M_MD5ENC: {
            char *s = argc > 0 ? xrc_to_str(ctx, argv[0]) : xs_strdup("");
            if (!s) s = xs_strdup("");
            char hex[33];
            xr_md5_hex((const unsigned char *)s, strlen(s), hex);
            free(s);
            return JS_NewString(ctx, hex);
        }
        case M_SERVERTIME:
            return JS_NewFloat64(ctx, (double)xr_now_ms());
        case M_STACKTRACE:
            return JS_NewString(ctx, "");
        case M_STARTPAGE:
            return JS_UNDEFINED;

        case M_REQ_STRING:
        case M_REQ_STRING_NEW:
        case M_REQ_STRING_ALL:
        case M_REQ_STRING_ALL_NEW:
        case M_REQ_STRING_ALL_LIST:
            return xr_cb_request(ctx, argc, argv, magic);

        case M_LOG: {
            char *msg = xr_join_args(ctx, argc, argv);
            if (msg) { xr_log(msg); free(msg); }
            return JS_UNDEFINED;
        }

        case M_URLPARAM: {
            char *url = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *name = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            if (!url || !name) { free(url); free(name); return JS_NULL; }
            char *q = strchr(url, '?');
            if (!q) { free(url); free(name); return JS_NULL; }
            q++;
            char *frag = strchr(q, '#');
            if (frag) *frag = 0;
            char *save = NULL;
            char *tok = strtok_r(q, "&", &save);
            char *result = NULL;
            while (tok) {
                char *eq = strchr(tok, '=');
                if (eq) {
                    *eq = 0;
                    if (strcmp(tok, name) == 0) {
                        result = xs_strdup(eq + 1);
                        break;
                    }
                }
                tok = strtok_r(NULL, "&", &save);
            }
            free(url); free(name);
            if (!result) return JS_NULL;
            /* percent-decode + '+' -> space */
            size_t n = strlen(result);
            char *dec = (char *)malloc(n + 1);
            size_t o = 0;
            for (size_t i = 0; i < n; i++) {
                char c = result[i];
                if (c == '+') dec[o++] = ' ';
                else if (c == '%' && i + 2 < n && isxdigit((unsigned char)result[i+1]) && isxdigit((unsigned char)result[i+2])) {
                    char h[3] = { result[i+1], result[i+2], 0 };
                    dec[o++] = (char)strtol(h, NULL, 16);
                    i += 2;
                } else dec[o++] = c;
            }
            dec[o] = 0;
            free(result);
            JSValue rv = JS_NewString(ctx, dec);
            free(dec);
            return rv;
        }

        case M_B64_ENC: {
            char *s = argc > 0 ? xrc_to_str(ctx, argv[0]) : xs_strdup("");
            if (!s) s = xs_strdup("");
            char *b = xr_b64_encode((const unsigned char *)s, strlen(s));
            free(s);
            JSValue v = JS_NewString(ctx, b ? b : "");
            free(b);
            return v;
        }
        case M_B64_DEC: {
            char *s = argc > 0 ? xrc_to_str(ctx, argv[0]) : xs_strdup("");
            size_t n = 0;
            unsigned char *d = xr_b64_decode(s ? s : "", &n);
            free(s);
            JSValue v = JS_NewStringLen(ctx, (const char *)d, n);
            free(d);
            return v;
        }
        case M_B64_CONCAT: {
            char *a = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *b = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            size_t na = 0, nb = 0;
            unsigned char *da = xr_b64_decode(a ? a : "", &na);
            unsigned char *db = xr_b64_decode(b ? b : "", &nb);
            unsigned char *m = (unsigned char *)malloc(na + nb + 1);
            if (na) memcpy(m, da, na);
            if (nb) memcpy(m + na, db, nb);
            char *enc = xr_b64_encode(m, na + nb);
            free(da); free(db); free(m); free(a); free(b);
            JSValue v = JS_NewString(ctx, enc ? enc : "");
            free(enc);
            return v;
        }
        case M_RANDSTR: {
            int len = 16;
            if (argc > 0) { int32_t l = 0; if (JS_ToInt32(ctx, &l, argv[0]) == 0 && l > 0 && l <= 256) len = l; }
            static const char chars[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
            char buf[257];
            for (int i = 0; i < len; i++) buf[i] = chars[xr_rand32() % (sizeof(chars) - 1)];
            buf[len] = 0;
            return JS_NewString(ctx, buf);
        }
        case M_RANDINT: {
            int32_t a = 0, b = 100;
            if (argc == 1) { JS_ToInt32(ctx, &b, argv[0]); a = 0; }
            else if (argc >= 2) { JS_ToInt32(ctx, &a, argv[0]); JS_ToInt32(ctx, &b, argv[1]); }
            if (b < a) { int32_t t = a; a = b; b = t; }
            if (b == a) return JS_NewInt32(ctx, a);
            uint32_t span = (uint32_t)(b - a);
            return JS_NewInt32(ctx, a + (int32_t)(xr_rand32() % span));
        }
        case M_DATEFMT: {
            double ms = (double)xr_now_ms();
            if (argc > 0) {
                double d = 0;
                JSValue v = argv[0];
                if (JS_ToFloat64(ctx, &d, v) == 0 && d > 0) {
                    ms = d > 1e11 ? d : d * 1000.0;
                }
            }
            char *pat = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            if (!pat) pat = xs_strdup("yyyy-MM-dd HH:mm:ss");
            char *fmt = xr_java_fmt_to_strftime(pat);
            free(pat);
            time_t t = (time_t)((long long)ms / 1000);
            struct tm tmv;
#if defined(_WIN32)
            localtime_s(&tmv, &t);
#else
            localtime_r(&t, &tmv);
#endif
            char out[128];
            size_t n = strftime(out, sizeof(out), fmt ? fmt : "%Y-%m-%d %H:%M:%S", &tmv);
            free(fmt);
            if (n == 0) out[0] = 0;
            return JS_NewString(ctx, out);
        }
        case M_DATEBETWEEN: {
            double a = 0, b = 0;
            if (argc > 0) JS_ToFloat64(ctx, &a, argv[0]);
            if (argc > 1) JS_ToFloat64(ctx, &b, argv[1]); else b = (double)xr_now_ms();
            if (a > 1e11 && b > 1e11) { a /= 1000.0; b /= 1000.0; }
            double diff = b - a; if (diff < 0) diff = -diff;
            long long secs = (long long)diff;
            char buf[96];
            long long d = secs / 86400; secs %= 86400;
            long long h = secs / 3600; secs %= 3600;
            long long m = secs / 60; secs %= 60;
            if (d > 0) snprintf(buf, sizeof(buf), "%lld天%lld小时%lld分钟", d, h, m);
            else if (h > 0) snprintf(buf, sizeof(buf), "%lld小时%lld分钟", h, m);
            else if (m > 0) snprintf(buf, sizeof(buf), "%lld分钟%lld秒", m, secs);
            else snprintf(buf, sizeof(buf), "%lld秒", secs);
            return JS_NewString(ctx, buf);
        }
        case M_SYSADDTASK: {
            /* addTask(src [, runAtMs [, taskId [, title [, displayName]]]]) -> bool */
            char *src = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!src) return JS_FALSE;
            double runAt = (double)xr_now_ms();
            if (argc > 1) {
                double d = 0;
                if (JS_ToFloat64(ctx, &d, argv[1]) == 0 && d > 0) {
                    runAt = d > 1e11 ? d : d; /* ms expected */
                }
            }
            char *tid = argc > 2 ? xrc_to_str(ctx, argv[2]) : xs_strdup("");
            char *title = argc > 3 ? xrc_to_str(ctx, argv[3]) : xs_strdup("");
            char *disp = argc > 4 ? xrc_to_str(ctx, argv[4]) : xs_strdup("");
            /* store as a timer entry (JSON) in kv ns "xr.timer", key = generated */
            char key[64];
            snprintf(key, sizeof(key), "t%llu_%u", (unsigned long long)xr_now_ms(), xr_rand32() % 100000);
            if (OPS && OPS->kvSet) {
                /* build JSON manually escaping src minimal (use QuickJS stringify of a JS object) */
                JSValue o = JS_NewObject(ctx);
                JS_SetPropertyStr(ctx, o, "id", JS_NewString(ctx, key));
                JS_SetPropertyStr(ctx, o, "source", JS_NewString(ctx, src));
                JS_SetPropertyStr(ctx, o, "runAt", JS_NewFloat64(ctx, runAt));
                JS_SetPropertyStr(ctx, o, "taskId", JS_NewString(ctx, tid ? tid : ""));
                JS_SetPropertyStr(ctx, o, "title", JS_NewString(ctx, title ? title : ""));
                JS_SetPropertyStr(ctx, o, "displayName", JS_NewString(ctx, disp ? disp : ""));
                char *json = xrc_to_json(ctx, o);
                JS_FreeValue(ctx, o);
                if (json) { OPS->kvSet(HOPS, "xr.timer", key, json); free(json); }
            }
            free(src); free(tid); free(title); free(disp);
            return JS_TRUE;
        }

        /* TeamOperationCache (per-run in memory via JS object stored on ctx opaque? use kv under run scope) */
        case M_TOC_GET: {
            char *k = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!k) return JS_NULL;
            char *v = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.toc", k) : NULL;
            free(k);
            if (!v) return JS_NULL;
            JSValue j = xrc_parse_json(ctx, v);
            free(v);
            return j;
        }
        case M_TOC_PUT: {
            char *k = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!k) return JS_UNDEFINED;
            char *v = argc > 1 ? xrc_to_json(ctx, argv[1]) : xs_strdup("null");
            if (OPS && OPS->kvSet) OPS->kvSet(HOPS, "xr.toc", k, v ? v : "null");
            free(k); free(v);
            return JS_UNDEFINED;
        }
        case M_TOC_REMOVE: {
            char *k = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (k && OPS && OPS->kvSet) OPS->kvSet(HOPS, "xr.toc", k, "");
            free(k);
            return JS_UNDEFINED;
        }

        case M_HTTP_GET:
        case M_HTTP_POST:
        case M_HTTP_POSTFORM:
        case M_HTTP_EXCHANGE:
        case M_HTTP_BYTESB64:
        case M_HTTP_MULTIPART: {
            char *url = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!url) return JS_NULL;
            char *body = NULL, *headers = NULL;
            const char *method = "GET";
            if (magic == M_HTTP_EXCHANGE) {
                /* exchange(method, url, body, headers, options) */
                free(url);
                url = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
                if (!url) return JS_NULL;
                char *m = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
                if (m) { method = strcasecmp(m, "POST") == 0 ? "POST" : (strcasecmp(m, "PUT") == 0 ? "PUT" : (strcasecmp(m, "DELETE") == 0 ? "DELETE" : "GET")); free(m); }
                body = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
                headers = argc > 3 ? xrc_to_str(ctx, argv[3]) : NULL;
            } else if (magic == M_HTTP_GET) {
                method = "GET";
                if (argc > 1) {
                    char *data = xrc_to_str(ctx, argv[1]);
                    if (data && data[0]) {
                        char *qs = NULL;
                        const char *p = data;
                        while (*p == ' ' || *p == '\n' || *p == '\t') p++;
                        if (*p == '{') {
                            qs = xr_json_obj_to_query(ctx, p);
                            if (qs && !qs[0]) { free(qs); qs = NULL; }
                        }
                        if (qs) {
                            char *nu = xs_asprintf("%s%s%s", url, strchr(url, '?') ? "&" : "?", qs);
                            free(url); url = nu; free(qs);
                        } else if (*p != '{') {
                            char *nu = xs_asprintf("%s%s%s", url, strchr(url, '?') ? "&" : "?", data);
                            free(url); url = nu;
                        }
                    }
                    free(data);
                }
                headers = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            } else if (magic == M_HTTP_POST) {
                method = "POST";
                body = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
                headers = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            } else if (magic == M_HTTP_POSTFORM) {
                method = "POST";
                body = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
                headers = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            } else { /* getBytesBase64 / postMultipartBase64 */
                method = (magic == M_HTTP_POSTFORM) ? "POST" : "GET";
                body = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
                headers = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            }
            long status = 0;
            char *respHeaders = NULL, *setCookies = NULL;
            char *respBody = xr_http_do(ctx, method, url, body, headers, &status, &respHeaders, &setCookies);
            free(url); free(body); free(headers);
            if (magic == M_HTTP_BYTESB64) {
                free(respHeaders); free(setCookies);
                if (!respBody) return JS_NewString(ctx, "");
                char *b64 = xr_b64_encode((const unsigned char *)respBody, strlen(respBody));
                free(respBody);
                JSValue v = JS_NewString(ctx, b64 ? b64 : "");
                free(b64);
                return v;
            }
            if (magic == M_HTTP_EXCHANGE) {
                JSValue o = JS_NewObject(ctx);
                JS_SetPropertyStr(ctx, o, "success", JS_NewBool(ctx, respBody != NULL && status >= 200 && status < 300));
                JS_SetPropertyStr(ctx, o, "status", JS_NewInt32(ctx, (int)status));
                if (respBody) JS_SetPropertyStr(ctx, o, "body", JS_NewString(ctx, respBody));
                else JS_SetPropertyStr(ctx, o, "body", JS_NewString(ctx, ""));
                if (respHeaders) {
                    JSValue hj = xrc_parse_json(ctx, respHeaders);
                    JS_SetPropertyStr(ctx, o, "headers", hj);
                }
                if (setCookies) {
                    JSValue cj = xrc_parse_json(ctx, setCookies);
                    JS_SetPropertyStr(ctx, o, "setCookies", cj);
                }
                char *json = xrc_to_json(ctx, o);
                JS_FreeValue(ctx, o);
                free(respBody); free(respHeaders); free(setCookies);
                if (!json) return JS_NULL;
                JSValue ret = JS_NewString(ctx, json);
                free(json);
                return ret;
            }
            free(respHeaders); free(setCookies);
            if (!respBody) return JS_NULL;
            JSValue v = JS_NewString(ctx, respBody);
            free(respBody);
            return v;
        }

        /* ---------------- BaseHook / baseHook ---------------- */
        case M_HOOK_GETBOOL: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            int b = 0;
            if (v) {
                b = (strcmp(v, "true") == 0 || strcmp(v, "1") == 0 || strcmp(v, "TRUE") == 0);
                free(v);
            }
            return JS_NewBool(ctx, b);
        }
        case M_HOOK_GETINT: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            long val = v ? strtol(v, NULL, 10) : 0;
            free(v);
            return JS_NewInt32(ctx, (int32_t)val);
        }
        case M_HOOK_GETFLOAT: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            double val = v ? atof(v) : 0;
            free(v);
            return JS_NewFloat64(ctx, val);
        }
        case M_HOOK_GETSTR: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            if (!v) return JS_NULL;
            JSValue r = JS_NewString(ctx, v);
            free(v);
            return r;
        }
        case M_HOOK_GETLIST: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            if (!v) return JS_NewArray(ctx);
            JSValue j = xrc_parse_json(ctx, v);
            free(v);
            if (!JS_IsObject(j) || !JS_IsArray(ctx, j)) {
                JS_FreeValue(ctx, j);
                return JS_NewArray(ctx);
            }
            return j;
        }
        case M_HOOK_GETMAP: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            if (!v) return JS_NULL;
            JSValue j = xrc_parse_json(ctx, v);
            free(v);
            if (!JS_IsObject(j)) { JS_FreeValue(ctx, j); return JS_NULL; }
            return j;
        }
        case M_HOOK_SAVEVALUE: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *val = argc > 1 ? xrc_to_str(ctx, argv[1]) : xs_strdup("");
            if (OPS && OPS->configSet) OPS->configSet(HOPS, aid, val ? val : "");
            free(val);
            return JS_UNDEFINED;
        }
        case M_HOOK_GETUSERACTION: {
            int32_t aid = 0;
            if (argc > 0) JS_ToInt32(ctx, &aid, argv[0]);
            char *v = (OPS && OPS->configGet) ? OPS->configGet(HOPS, aid) : NULL;
            if (!v) return JS_NULL;
            JSValue r = JS_NewString(ctx, v);
            free(v);
            return r;
        }
        case M_HOOK_GETFRIENDNAME: {
            char *uid = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *n = (OPS && OPS->friendName) ? OPS->friendName(HOPS, uid ? uid : "") : NULL;
            free(uid);
            if (!n) return JS_NULL;
            JSValue r = JS_NewString(ctx, n);
            free(n);
            return r;
        }

        /* ---------------- TaskRecord ---------------- */
        case M_TR_SAVE: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *userId = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *expand = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            double state = 0;
            if (argc > 3) JS_ToFloat64(ctx, &state, argv[3]);
            char *desc = argc > 4 ? xrc_to_str(ctx, argv[4]) : NULL;
            double rid = 0;
            if (argc > 5) JS_ToFloat64(ctx, &rid, argv[5]);
            JSValue arr = xr_tr_load(ctx);
            JSValue rec = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, rec, "id", JS_NewInt32(ctx, (int)rid));
            JS_SetPropertyStr(ctx, rec, "name", JS_NewString(ctx, name ? name : ""));
            JS_SetPropertyStr(ctx, rec, "userId", JS_NewString(ctx, userId ? userId : ""));
            JS_SetPropertyStr(ctx, rec, "expand", JS_NewString(ctx, expand ? expand : ""));
            JS_SetPropertyStr(ctx, rec, "state", JS_NewInt32(ctx, (int)state));
            JS_SetPropertyStr(ctx, rec, "description", JS_NewString(ctx, desc ? desc : ""));
            JS_SetPropertyStr(ctx, rec, "completionTime", JS_NewFloat64(ctx, (double)xr_now_ms()));
            JS_SetPropertyStr(ctx, rec, "host", JS_NewString(ctx, "ALIPAY"));
            uint32_t n = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            JS_SetPropertyUint32(ctx, arr, n, rec);
            xr_tr_store(ctx, arr);
            JS_FreeValue(ctx, arr);
            free(name); free(userId); free(expand); free(desc);
            return JS_TRUE;
        }
        case M_TR_HASTODAY:
        case M_TR_HASMONTH:
        case M_TR_HASWEEK:
        case M_TR_HAS12H:
        case M_TR_HAS3H: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *userId = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *key = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            JSValue arr = xr_tr_load(ctx);
            long long now = xr_now_ms(), ws = 0, we = 0;
            if (magic == M_TR_HASTODAY) xr_today_window(now, &ws, &we);
            else if (magic == M_TR_HASWEEK) xr_week_window(now, &ws, &we);
            else if (magic == M_TR_HASMONTH) xr_month_window(now, &ws, &we);
            else if (magic == M_TR_HAS12H) xr_aligned_window(now, 12, &ws, &we);
            else xr_aligned_window(now, 3, &ws, &we);
            int ok = xr_tr_has_window(ctx, arr, name, userId, key, ws, we);
            JS_FreeValue(ctx, arr);
            free(name); free(userId); free(key);
            return JS_NewBool(ctx, ok);
        }
        case M_TR_GETTODAY: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *key = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *userId = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            JSValue arr = xr_tr_load(ctx);
            JSValue rec = JS_NULL;
            if (xr_tr_find_today(ctx, arr, name, userId, key, &rec)) {
                /* keep rec (owned) */
            } else rec = JS_NULL;
            JS_FreeValue(ctx, arr);
            free(name); free(key); free(userId);
            return rec;
        }
        case M_TR_GETTODAYS: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *keysJson = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *userId = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            JSValue arr = xr_tr_load(ctx);
            JSValue out = JS_NewArray(ctx);
            JSValue keys = keysJson ? xrc_parse_json(ctx, keysJson) : JS_NULL;
            uint32_t kn = 0;
            if (JS_IsObject(keys)) {
                JSValue lv = JS_GetPropertyStr(ctx, keys, "length");
                JS_ToUint32(ctx, &kn, lv); JS_FreeValue(ctx, lv);
            }
            uint32_t oi = 0;
            for (uint32_t i = 0; i < kn; i++) {
                JSValue kv = JS_GetPropertyUint32(ctx, keys, i);
                char *k = xrc_to_str(ctx, kv);
                JS_FreeValue(ctx, kv);
                if (!k) continue;
                JSValue rec = JS_NULL;
                if (xr_tr_find_today(ctx, arr, name, userId, k, &rec)) {
                    JS_SetPropertyUint32(ctx, out, oi++, rec);
                }
                free(k);
            }
            JS_FreeValue(ctx, keys);
            JS_FreeValue(ctx, arr);
            free(name); free(keysJson); free(userId);
            return out;
        }
        case M_TR_HASINTERVAL: {
            /* hasIntervalHours(displayName, hours, userId, key) */
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            int32_t hours = 1;
            if (argc > 1) JS_ToInt32(ctx, &hours, argv[1]);
            char *userId = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            char *key = argc > 3 ? xrc_to_str(ctx, argv[3]) : NULL;
            JSValue arr = xr_tr_load(ctx);
            long long ws = 0, we = 0;
            xr_aligned_window(xr_now_ms(), hours, &ws, &we);
            int ok = xr_tr_has_window(ctx, arr, name, userId, key, ws, we);
            JS_FreeValue(ctx, arr);
            free(name); free(userId); free(key);
            return JS_NewBool(ctx, ok);
        }
        case M_TR_HASTODAYCOUNT: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *userId = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *key = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            int32_t want = 1;
            if (argc > 3) JS_ToInt32(ctx, &want, argv[3]);
            JSValue arr = xr_tr_load(ctx);
            long long ws = 0, we = 0;
            xr_today_window(xr_now_ms(), &ws, &we);
            int count = 0;
            uint32_t n = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            for (uint32_t i = 0; i < n; i++) {
                JSValue rec = JS_GetPropertyUint32(ctx, arr, i);
                if (xr_tr_match(ctx, rec, name, userId, key) && xr_tr_in_window(ctx, rec, ws, we)) count++;
                JS_FreeValue(ctx, rec);
            }
            JS_FreeValue(ctx, arr);
            free(name); free(userId); free(key);
            return JS_NewBool(ctx, count >= want);
        }
        case M_TR_GETLAST:
        case M_TR_GETLASTEXPAND: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *userId = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            JSValue arr = xr_tr_load(ctx);
            uint32_t n = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            double best = -1; JSValue bestRec = JS_NULL;
            for (uint32_t i = 0; i < n; i++) {
                JSValue rec = JS_GetPropertyUint32(ctx, arr, i);
                if (xr_tr_match(ctx, rec, name, userId, NULL)) {
                    double t = xrc_get_num(ctx, rec, "completionTime");
                    if (t > best) { best = t; if (!JS_IsNull(bestRec)) JS_FreeValue(ctx, bestRec); bestRec = rec; continue; }
                }
                JS_FreeValue(ctx, rec);
            }
            JS_FreeValue(ctx, arr);
            free(name); free(userId);
            if (magic == M_TR_GETLASTEXPAND) {
                if (JS_IsNull(bestRec)) return JS_NULL;
                char *e = xrc_get_str(ctx, bestRec, "expand");
                JS_FreeValue(ctx, bestRec);
                if (!e) return JS_NULL;
                JSValue r = JS_NewString(ctx, e);
                free(e);
                return r;
            }
            return bestRec;
        }
        case M_TR_HAS: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *userId = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *key = argc > 2 ? xrc_to_str(ctx, argv[2]) : NULL;
            JSValue arr = xr_tr_load(ctx);
            uint32_t n = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            int found = 0;
            for (uint32_t i = 0; i < n; i++) {
                JSValue rec = JS_GetPropertyUint32(ctx, arr, i);
                if (xr_tr_match(ctx, rec, name, userId, key)) found = 1;
                JS_FreeValue(ctx, rec);
                if (found) break;
            }
            JS_FreeValue(ctx, arr);
            free(name); free(userId); free(key);
            return JS_NewBool(ctx, found);
        }

        /* ---------------- Extensions / RuntimeInfo / Statistics ---------------- */
        case M_EXT_SAVE: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!name) return JS_UNDEFINED;
            char *data = argc > 1 ? xrc_to_str(ctx, argv[1]) : xs_strdup("");
            if (OPS && OPS->kvSet) OPS->kvSet(HOPS, "xr.ext", name, data ? data : "");
            free(name); free(data);
            return JS_UNDEFINED;
        }
        case M_EXT_GETBYNAME: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!name) return JS_NULL;
            char *v = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.ext", name) : NULL;
            if (!v) { free(name); return JS_NULL; }
            JSValue o = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, name));
            JS_SetPropertyStr(ctx, o, "version", JS_NewInt32(ctx, 1));
            JS_SetPropertyStr(ctx, o, "data", JS_NewString(ctx, v));
            free(v); free(name);
            return o;
        }
        case M_EXT_GETTASKLIST: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!name) return JS_NULL;
            char *v = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.ext", name) : NULL;
            free(name);
            if (!v) return JS_NULL;
            JSValue j = xrc_parse_json(ctx, v);
            free(v);
            if (!JS_IsObject(j)) { JS_FreeValue(ctx, j); return JS_NULL; }
            return j;
        }
        case M_EXT_GETLIST:
            return JS_NULL;
        case M_EXT_GETBYNAMES:
            return JS_NULL;

        case M_RT_HAS: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!name) return JS_FALSE;
            char *v = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.rt", name) : NULL;
            free(name);
            int has = v && v[0] != 0;
            free(v);
            return JS_NewBool(ctx, has);
        }
        case M_RT_SAVE: {
            char *name = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            if (!name) return JS_UNDEFINED;
            char *v = argc > 1 ? xrc_to_str(ctx, argv[1]) : xs_strdup("1");
            if (OPS && OPS->kvSet) OPS->kvSet(HOPS, "xr.rt", name, v ? v : "1");
            free(name); free(v);
            return JS_UNDEFINED;
        }

        case M_STAT_SAVE: {
            /* save(type, name, value, userId) */
            double type = 0, value = 0;
            if (argc > 0) JS_ToFloat64(ctx, &type, argv[0]);
            char *name = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            if (argc > 2) JS_ToFloat64(ctx, &value, argv[2]);
            char *uid = argc > 3 ? xrc_to_str(ctx, argv[3]) : NULL;
            char *stored = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.stat", "list") : NULL;
            JSValue arr = stored ? xrc_parse_json(ctx, stored) : JS_NULL;
            free(stored);
            if (!JS_IsObject(arr) || !JS_IsArray(ctx, arr)) { JS_FreeValue(ctx, arr); arr = JS_NewArray(ctx); }
            JSValue rec = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, rec, "type", JS_NewInt32(ctx, (int)type));
            JS_SetPropertyStr(ctx, rec, "name", JS_NewString(ctx, name ? name : ""));
            JS_SetPropertyStr(ctx, rec, "value", JS_NewFloat64(ctx, value));
            JS_SetPropertyStr(ctx, rec, "userId", JS_NewString(ctx, uid ? uid : ""));
            JS_SetPropertyStr(ctx, rec, "time", JS_NewFloat64(ctx, (double)xr_now_ms()));
            uint32_t n = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            JS_SetPropertyUint32(ctx, arr, n, rec);
            char *json = xrc_to_json(ctx, arr);
            if (json && OPS && OPS->kvSet) OPS->kvSet(HOPS, "xr.stat", "list", json);
            free(json);
            JS_FreeValue(ctx, arr);
            free(name); free(uid);
            return JS_UNDEFINED;
        }
        case M_STAT_GETTODAYLIST: {
            /* getTodayList(userId, typesJson) */
            char *uid = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *typesJson = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            char *stored = OPS && OPS->kvGet ? OPS->kvGet(HOPS, "xr.stat", "list") : NULL;
            JSValue arr = stored ? xrc_parse_json(ctx, stored) : JS_NULL;
            free(stored);
            if (!JS_IsObject(arr) || !JS_IsArray(ctx, arr)) { JS_FreeValue(ctx, arr); free(uid); free(typesJson); return JS_NewArray(ctx); }
            long long ws = 0, we = 0;
            xr_today_window(xr_now_ms(), &ws, &we);
            JSValue out = JS_NewArray(ctx);
            uint32_t oi = 0, n = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            for (uint32_t i = 0; i < n; i++) {
                JSValue rec = JS_GetPropertyUint32(ctx, arr, i);
                double t = xrc_get_num(ctx, rec, "time");
                char *ru = xrc_get_str(ctx, rec, "userId");
                int ok = (t >= (double)ws && t < (double)we);
                if (ok && uid && (!ru || strcmp(ru, uid) != 0)) ok = 0;
                free(ru);
                if (ok) JS_SetPropertyUint32(ctx, out, oi++, JS_DupValue(ctx, rec));
                JS_FreeValue(ctx, rec);
            }
            JS_FreeValue(ctx, arr);
            free(uid); free(typesJson);
            return out;
        }

        case M_NOTIFY: {
            char *text = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *url = argc > 1 ? xrc_to_str(ctx, argv[1]) : NULL;
            if (OPS && OPS->notify) OPS->notify(HOPS, text ? text : "", url ? url : "");
            xr_logf("[notify] %s", text ? text : "");
            free(text); free(url);
            return JS_UNDEFINED;
        }

        case M_DEBUG_AUTHCODE: {
            char *appId = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *code = (OPS && OPS->authCode) ? OPS->authCode(HOPS, appId ? appId : "") : NULL;
            free(appId);
            if (!code) return JS_NULL;
            JSValue r = JS_NewString(ctx, code);
            free(code);
            return r;
        }

        case M_BTR_GETUNIQUEID: {
            char buf[64];
            snprintf(buf, sizeof(buf), "%llu%u", (unsigned long long)xr_now_ms(), xr_rand32() % 100000);
            return JS_NewString(ctx, buf);
        }

        case M_MTOP_STRUCTURED: {
            /* __requestStructured(api, dataText, usePost, optionsText, delay) -> JSON text */
            char *api = argc > 0 ? xrc_to_str(ctx, argv[0]) : NULL;
            char *dataText = argc > 1 ? xrc_to_str(ctx, argv[1]) : xs_strdup("{}");
            int usePost = argc > 2 ? JS_ToBool(ctx, argv[2]) : 0;
            char *optionsText = argc > 3 ? xrc_to_str(ctx, argv[3]) : NULL;
            long delay = 0;
            if (argc > 4) { double d = 0; JS_ToFloat64(ctx, &d, argv[4]); delay = (long)d; }
            char *out = NULL;
            if (OPS && OPS->mtop && api) {
                out = OPS->mtop(HOPS, api, dataText ? dataText : "{}", usePost, optionsText, delay);
            }
            free(api); free(dataText); free(optionsText);
            if (!out) return JS_NULL;
            JSValue r = JS_NewString(ctx, out);
            free(out);
            return r;
        }

        case M_OTHERUSER_SAVE:
            return JS_UNDEFINED;
        case M_OTHERUSER_COUNT:
            return JS_NewInt32(ctx, 0);

        case M_CRYPTO_STUB:
            return JS_NULL;

        default:
            return JS_UNDEFINED;
    }
}

/* register helper */
static void xr_fn(JSContext *ctx, JSValue obj, const char *name, int magic) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewCFunctionData(ctx, xr_cb, 0, magic, 0, NULL));
}
static void xr_str_prop(JSContext *ctx, JSValue obj, const char *name, const char *val) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewString(ctx, val ? val : ""));
}
static void xr_int_prop(JSContext *ctx, JSValue obj, const char *name, int val) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewInt32(ctx, val));
}

/* ========================================================================= */
/* global registration                                                       */
/* ========================================================================= */

static void xr_register_globals(JSContext *ctx, const char *displayName, const char *tag,
                                int executeIntervalMs) {
    JSValue g = JS_GetGlobalObject(ctx);
    const XRHostOps *ops = g_run->ops;

    xr_str_prop(ctx, g, "displayName", displayName ? displayName : "");
    xr_str_prop(ctx, g, "tag", tag ? tag : "");
    xr_str_prop(ctx, g, "hostVersionName", ops->hostVersionName ? ops->hostVersionName : "");
    JS_SetPropertyStr(ctx, g, "expand", JS_NULL);
    xr_int_prop(ctx, g, "state", 0);
    xr_int_prop(ctx, g, "executeIntervalInt", executeIntervalMs);
    JS_SetPropertyStr(ctx, g, "lastLocationInfo", JS_NULL);
    JS_SetPropertyStr(ctx, g, "hook", JS_NULL);

    /* requestString family */
    xr_fn(ctx, g, "requestString", M_REQ_STRING);
    xr_fn(ctx, g, "requestStringNew", M_REQ_STRING_NEW);
    xr_fn(ctx, g, "requestStringAll", M_REQ_STRING_ALL);
    xr_fn(ctx, g, "requestStringAllNew", M_REQ_STRING_ALL_NEW);
    xr_fn(ctx, g, "requestStringAllList", M_REQ_STRING_ALL_LIST);
    xr_fn(ctx, g, "requestRpc", M_STUB_NULL);
    xr_fn(ctx, g, "getPreFetchData", M_STUB_NULL);
    xr_fn(ctx, g, "getStackTrace", M_STACKTRACE);
    xr_fn(ctx, g, "startPage", M_STARTPAGE);
    xr_fn(ctx, g, "getServerTime", M_SERVERTIME);
    xr_fn(ctx, g, "sleep", M_SLEEP);
    xr_fn(ctx, g, "uuid", M_UUID);
    xr_fn(ctx, g, "md5Encode", M_MD5ENC);

    /* Log */
    JSValue logObj = JS_NewObject(ctx);
    const char *logNames[] = {"other","error","farm","forest","debug","record","i","printStackTrace"};
    for (unsigned i = 0; i < sizeof(logNames) / sizeof(logNames[0]); i++) xr_fn(ctx, logObj, logNames[i], M_LOG);
    JS_SetPropertyStr(ctx, g, "Log", logObj);

    /* UrlUtils */
    JSValue urlUtils = JS_NewObject(ctx);
    xr_fn(ctx, urlUtils, "getUrlParam", M_URLPARAM);
    JS_SetPropertyStr(ctx, g, "UrlUtils", urlUtils);

    /* HttpSettings */
    JSValue hs = JS_NewObject(ctx);
    xr_str_prop(ctx, hs, "TASK_RECORD_PUSH", "app/task/record/");
    xr_str_prop(ctx, hs, "GET_CONFIG", "app/task/getConfig/");
    xr_str_prop(ctx, hs, "ADD_CONFIG", "app/task/addConfig/");
    xr_str_prop(ctx, hs, "ADD_ASSIST_CODE", "app/task/addAssistCode/");
    xr_str_prop(ctx, hs, "GET_ASSIST_LIST", "app/task/");
    xr_fn(ctx, hs, "postJson", M_STUB_NULL);
    xr_fn(ctx, hs, "postSignedJson", M_STUB_NULL);
    xr_fn(ctx, hs, "put", M_STUB_NULL);
    xr_fn(ctx, hs, "putSignedJson", M_STUB_NULL);
    xr_fn(ctx, hs, "getHttp", M_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "HttpSettings", hs);

    /* TeamOperationCache */
    JSValue toc = JS_NewObject(ctx);
    xr_fn(ctx, toc, "get", M_TOC_GET);
    xr_fn(ctx, toc, "put", M_TOC_PUT);
    xr_fn(ctx, toc, "remove", M_TOC_REMOVE);
    JS_SetPropertyStr(ctx, g, "TeamOperationCache", toc);

    /* Http */
    JSValue http = JS_NewObject(ctx);
    xr_fn(ctx, http, "postForm", M_HTTP_POSTFORM);
    xr_fn(ctx, http, "post", M_HTTP_POST);
    xr_fn(ctx, http, "get", M_HTTP_GET);
    xr_fn(ctx, http, "exchange", M_HTTP_EXCHANGE);
    xr_fn(ctx, http, "getBytesBase64", M_HTTP_BYTESB64);
    xr_fn(ctx, http, "postMultipartBase64", M_HTTP_MULTIPART);
    JS_SetPropertyStr(ctx, g, "Http", http);

    /* RandomUtil */
    JSValue randu = JS_NewObject(ctx);
    xr_fn(ctx, randu, "getRandomString", M_RANDSTR);
    xr_fn(ctx, randu, "getRandom", M_RANDINT);
    JS_SetPropertyStr(ctx, g, "RandomUtil", randu);

    /* Base64 */
    JSValue b64 = JS_NewObject(ctx);
    xr_fn(ctx, b64, "encodeToString", M_B64_ENC);
    xr_fn(ctx, b64, "decode", M_B64_DEC);
    xr_fn(ctx, b64, "concat", M_B64_CONCAT);
    JS_SetPropertyStr(ctx, g, "Base64", b64);

    /* SystemTimer */
    JSValue timer = JS_NewObject(ctx);
    xr_fn(ctx, timer, "addTask", M_SYSADDTASK);
    JS_SetPropertyStr(ctx, g, "SystemTimer", timer);

    /* DateUtil */
    JSValue du = JS_NewObject(ctx);
    xr_fn(ctx, du, "formatDate", M_DATEFMT);
    xr_fn(ctx, du, "formatBetween", M_DATEBETWEEN);
    JS_SetPropertyStr(ctx, g, "DateUtil", du);

    /* BaseHook / baseHook */
    JSValue bh = JS_NewObject(ctx);
    xr_fn(ctx, bh, "getFriendName", M_HOOK_GETFRIENDNAME);
    xr_fn(ctx, bh, "getUserAction", M_HOOK_GETUSERACTION);
    xr_fn(ctx, bh, "getBoolean", M_HOOK_GETBOOL);
    xr_fn(ctx, bh, "getList", M_HOOK_GETLIST);
    xr_fn(ctx, bh, "getInt", M_HOOK_GETINT);
    xr_fn(ctx, bh, "getString", M_HOOK_GETSTR);
    xr_fn(ctx, bh, "getFloat", M_HOOK_GETFLOAT);
    xr_fn(ctx, bh, "getMap", M_HOOK_GETMAP);
    xr_fn(ctx, bh, "saveValue", M_HOOK_SAVEVALUE);
    xr_fn(ctx, bh, "showAction", M_STUB_UNDEF);
    xr_str_prop(ctx, bh, "userId", ops->userId ? ops->userId : "");
    xr_str_prop(ctx, bh, "userName", ops->userName ? ops->userName : "");
    JS_SetPropertyStr(ctx, bh, "isRealName", JS_NewBool(ctx, ops->isRealName ? 1 : 0));
    JS_SetPropertyStr(ctx, bh, "isUserLarge", JS_NewBool(ctx, ops->isUserLarge ? 1 : 0));
    JS_SetPropertyStr(ctx, g, "BaseHook", JS_DupValue(ctx, bh));
    JS_SetPropertyStr(ctx, g, "baseHook", bh);

    /* Action constants */
    JSValue action = JS_NewObject(ctx);
    xr_int_prop(ctx, action, "YD", 7000);
    xr_int_prop(ctx, action, "MYSL", 0);
    xr_int_prop(ctx, action, "QT", 100);
    xr_int_prop(ctx, action, "QT_HY", 1010);
    xr_int_prop(ctx, action, "ZMXY", 6000);
    xr_int_prop(ctx, action, "CONSUME_GOLD", 210000);
    xr_int_prop(ctx, action, "MYZY", 2000);
    xr_int_prop(ctx, action, "SQWZ", 13000);
    xr_int_prop(ctx, action, "HB", 6600);
    xr_int_prop(ctx, action, "MEMBER", 24000);
    xr_int_prop(ctx, action, "NC", 50000);
    xr_int_prop(ctx, action, "FAMILY", 220000);
    xr_int_prop(ctx, action, "HY", 10000);
    xr_int_prop(ctx, action, "HZ", 12000);
    xr_int_prop(ctx, action, "WSYH", 9000);
    xr_int_prop(ctx, action, "SP", 23000);
    xr_int_prop(ctx, action, "MYXC", 4000);
    JS_SetPropertyStr(ctx, g, "Action", action);

    /* BaseTaskRpcCall */
    JSValue btr = JS_NewObject(ctx);
    xr_fn(ctx, btr, "getUniqueId", M_BTR_GETUNIQUEID);
    xr_fn(ctx, btr, "handleType", M_STUB_FALSE);
    xr_fn(ctx, btr, "programInvoke", M_STUB_NULL);
    xr_fn(ctx, btr, "getAnswer", M_STUB_NULL);
    xr_fn(ctx, btr, "assistFriend", M_STUB_NULL);
    xr_fn(ctx, btr, "xlightPlugin", M_STUB_FALSE);
    xr_fn(ctx, btr, "answerQuestion", M_STUB_NULL);
    xr_fn(ctx, btr, "getCollectRpcEntity", M_STUB_NULL);
    xr_fn(ctx, btr, "handleErr", M_STUB_FALSE);
    xr_fn(ctx, btr, "queryHomePage", M_STUB_NULL);
    xr_fn(ctx, btr, "signInTrigger", M_STUB_NULL);
    xr_fn(ctx, btr, "doTask", M_STUB_NULL);
    xr_fn(ctx, btr, "trigger", M_STUB_NULL);
    xr_fn(ctx, btr, "gameTask", M_STUB_NULL);
    xr_fn(ctx, btr, "gameTaskNew", M_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "BaseTaskRpcCall", btr);

    /* NotificationUtil */
    JSValue nu = JS_NewObject(ctx);
    xr_fn(ctx, nu, "notify", M_NOTIFY);
    JS_SetPropertyStr(ctx, g, "NotificationUtil", nu);

    /* Statistics */
    JSValue st = JS_NewObject(ctx);
    xr_fn(ctx, st, "save", M_STAT_SAVE);
    xr_fn(ctx, st, "getTodayList", M_STAT_GETTODAYLIST);
    JS_SetPropertyStr(ctx, g, "Statistics", st);

    /* TaskRecord */
    JSValue tr = JS_NewObject(ctx);
    xr_fn(ctx, tr, "save", M_TR_SAVE);
    xr_fn(ctx, tr, "hasToday", M_TR_HASTODAY);
    xr_fn(ctx, tr, "getToday", M_TR_GETTODAY);
    xr_fn(ctx, tr, "getTodays", M_TR_GETTODAYS);
    xr_fn(ctx, tr, "hasMonth", M_TR_HASMONTH);
    xr_fn(ctx, tr, "hasWeek", M_TR_HASWEEK);
    xr_fn(ctx, tr, "hasEvery12Hours", M_TR_HAS12H);
    xr_fn(ctx, tr, "hasEvery3Hours", M_TR_HAS3H);
    xr_fn(ctx, tr, "hasIntervalHours", M_TR_HASINTERVAL);
    xr_fn(ctx, tr, "hasTodayCount", M_TR_HASTODAYCOUNT);
    xr_fn(ctx, tr, "getLast", M_TR_GETLAST);
    xr_fn(ctx, tr, "getLastExpand", M_TR_GETLASTEXPAND);
    xr_fn(ctx, tr, "has", M_TR_HAS);
    JS_SetPropertyStr(ctx, g, "TaskRecord", tr);

    /* Extensions */
    JSValue ext = JS_NewObject(ctx);
    xr_fn(ctx, ext, "save", M_EXT_SAVE);
    xr_fn(ctx, ext, "getList", M_EXT_GETLIST);
    xr_fn(ctx, ext, "getTaskList", M_EXT_GETTASKLIST);
    xr_fn(ctx, ext, "getByName", M_EXT_GETBYNAME);
    xr_fn(ctx, ext, "getByNames", M_EXT_GETBYNAMES);
    JS_SetPropertyStr(ctx, g, "Extensions", ext);

    /* RuntimeInfo */
    JSValue ri = JS_NewObject(ctx);
    xr_fn(ctx, ri, "has", M_RT_HAS);
    xr_fn(ctx, ri, "save", M_RT_SAVE);
    JS_SetPropertyStr(ctx, g, "RuntimeInfo", ri);

    /* Friend */
    JSValue fr = JS_NewObject(ctx);
    xr_fn(ctx, fr, "getListByUserId", M_STUB_NULL);
    xr_fn(ctx, fr, "addFriendAll", M_STUB_NULL);
    xr_fn(ctx, fr, "addFriend", M_STUB_NULL);
    xr_fn(ctx, fr, "addFriend1", M_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "Friend", fr);

    /* Debug */
    JSValue dbg = JS_NewObject(ctx);
    xr_fn(ctx, dbg, "callServiceMethod", M_STUB_NULL);
    xr_fn(ctx, dbg, "callStaticMethod", M_STUB_NULL);
    xr_fn(ctx, dbg, "callMethod", M_STUB_NULL);
    xr_fn(ctx, dbg, "getAlipayMiniMark", M_STUB_EMPTYSTR);
    xr_fn(ctx, dbg, "getAuthCode", M_DEBUG_AUTHCODE);
    xr_str_prop(ctx, dbg, "userAgent", "Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Mobile/15E148 Alipay");
    JS_SetPropertyStr(ctx, g, "Debug", dbg);

    /* Bridge */
    JSValue br = JS_NewObject(ctx);
    xr_fn(ctx, br, "getSecurityBodyWua", M_STUB_EMPTYSTR);
    xr_fn(ctx, br, "getAppToken", M_STUB_EMPTYSTR);
    xr_fn(ctx, br, "getClientInfo", M_STUB_NULL);
    xr_fn(ctx, br, "tradePay", M_STUB_NULL);
    xr_fn(ctx, br, "aliAutoLoginHavana", M_STUB_NULL);
    xr_fn(ctx, br, "renewIdlefishSession", M_STUB_NULL);
    xr_fn(ctx, br, "getAlipayMiniMark", M_STUB_EMPTYSTR);
    xr_fn(ctx, br, "getAuthCode", M_DEBUG_AUTHCODE);
    xr_str_prop(ctx, br, "userAgent", "Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Mobile/15E148 Alipay");
    JS_SetPropertyStr(ctx, g, "Bridge", br);

    /* Mtop: only the native __requestStructured; the JS prelude fills get/post/requestData */
    JSValue mtop = JS_NewObject(ctx);
    xr_fn(ctx, mtop, "__requestStructured", M_MTOP_STRUCTURED);
    JS_SetPropertyStr(ctx, g, "Mtop", mtop);

    /* VerifyIdentity */
    JSValue vi = JS_NewObject(ctx);
    xr_fn(ctx, vi, "getEnvData", M_STUB_NULL);
    xr_fn(ctx, vi, "verify", M_STUB_TRUE);
    JS_SetPropertyStr(ctx, g, "VerifyIdentity", vi);

    /* CryptoUtil */
    JSValue cu = JS_NewObject(ctx);
    xr_fn(ctx, cu, "openSslEncrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "openSslDecrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "aesCbcEncrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "aesCbcDecrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "lwEncrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "lwDecrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "gameDesGzipEncrypt", M_CRYPTO_STUB);
    xr_fn(ctx, cu, "gameDesGzipDecrypt", M_CRYPTO_STUB);
    JS_SetPropertyStr(ctx, g, "CryptoUtil", cu);

    /* OtherUser */
    JSValue ou = JS_NewObject(ctx);
    xr_fn(ctx, ou, "save", M_OTHERUSER_SAVE);
    xr_fn(ctx, ou, "count", M_OTHERUSER_COUNT);
    JS_SetPropertyStr(ctx, g, "OtherUser", ou);

    JSValue ai = JS_NewObject(ctx);
    xr_fn(ctx, ai, "invoke", M_STUB_NULL);
    JS_SetPropertyStr(ctx, g, "__xradiantAiChatNative", ai);

    JS_FreeValue(ctx, g);
}

/* ========================================================================= */
/* JS preludes (verbatim from XRadiant 4.0.0)                                */
/* ========================================================================= */

static const char kPreludeImport[] =
"'use strict';\n"
"\n"
"const modulePromises = new Map();\n"
"\n"
"function logImportFailure(error) {\n"
"    if (globalThis.Log && typeof globalThis.Log.printStackTrace === \"function\") {\n"
"        Log.printStackTrace(error.message + \"\\n\" + error.stack);\n"
"    }\n"
"}\n"
"\n"
"function isSealedModuleError(error) {\n"
"    return error != null && error.sealedModuleLoad === true;\n"
"}\n"
"\n"
"function withFallback(promise, hasFallback, fallback) {\n"
"    return hasFallback ? promise.catch(function(error) {\n"
"        if (isSealedModuleError(error)) throw error;\n"
"        return fallback;\n"
"    }) : promise;\n"
"}\n"
"\n"
"globalThis.safeImport = function(moduleName, fallback) {\n"
"    const hasFallback = arguments.length > 1;\n"
"    const normalizedName = typeof moduleName === \"string\" && moduleName.length > 0\n"
"        ? (moduleName.endsWith(\".js\") ? moduleName : moduleName + \".js\")\n"
"        : null;\n"
"\n"
"    if (normalizedName === null) {\n"
"        const error = new Error(\"safeImport requires a non-empty module name\");\n"
"        logImportFailure(error);\n"
"        if (hasFallback) {\n"
"            return Promise.resolve(fallback);\n"
"        }\n"
"        return Promise.reject(error);\n"
"    }\n"
"\n"
"    const cached = modulePromises.get(normalizedName);\n"
"    if (cached !== undefined) {\n"
"        return withFallback(cached, hasFallback, fallback);\n"
"    }\n"
"\n"
"    const promise = import(normalizedName)\n"
"        .then(function() {\n"
"            if (globalThis[normalizedName] === undefined) {\n"
"                throw new Error(\n"
"                    \"Module \" + normalizedName + \" did not publish globalThis[\" + normalizedName + \"]\",\n"
"                );\n"
"            }\n"
"            return globalThis[normalizedName];\n"
"        })\n"
"        .catch(function(error) {\n"
"            modulePromises.delete(normalizedName);\n"
"            logImportFailure(error);\n"
"            throw error;\n"
"        });\n"
"\n"
"    modulePromises.set(normalizedName, promise);\n"
"    return withFallback(promise, hasFallback, fallback);\n"
"};\n"
"\n"
"globalThis.safeRun = function(block, fallback) {\n"
"    if (arguments.length < 2) fallback = null;\n"
"    try {\n"
"        return block();\n"
"    } catch (error) {\n"
"        if (error.message === \"1009\" || error.message === \"1004\") throw error;\n"
"        Log.printStackTrace(error.message + \"\\n\" + error.stack);\n"
"        return fallback;\n"
"    }\n"
"};\n";

static const char kPreludeMtop[] =
"'use strict';\n"
"\n"
"(function() {\n"
"    const requestStructured = Mtop.__requestStructured;\n"
"\n"
"    function request(usePost, api, data, options, executeIntervalInt) {\n"
"        const dataText = JSON.stringify(data === undefined ? {} : data);\n"
"        const optionsText = JSON.stringify(options === undefined ? {} : options);\n"
"        const resultText = requestStructured(\n"
"            api,\n"
"            dataText,\n"
"            usePost,\n"
"            optionsText,\n"
"            executeIntervalInt,\n"
"        );\n"
"        return JSON.parse(resultText);\n"
"    }\n"
"\n"
"    Mtop.get = function(api, data, options, executeIntervalInt) {\n"
"        return request(false, api, data, options, executeIntervalInt);\n"
"    };\n"
"\n"
"    Mtop.post = function(api, data, options, executeIntervalInt) {\n"
"        return request(true, api, data, options, executeIntervalInt);\n"
"    };\n"
"\n"
"    Mtop.requestCap = function(captured, executeIntervalInt) {\n"
"        if (captured === null || typeof captured !== \"object\" || Array.isArray(captured)) {\n"
"            throw new TypeError(\"MTOP captured request must be an object\");\n"
"        }\n"
"\n"
"        const api = captured.api === undefined ? captured.apiName : captured.api;\n"
"        const data = captured.data === undefined ? {} : captured.data;\n"
"        const method = captured.method === undefined\n"
"            ? (captured.usePost === false ? \"GET\" : \"POST\")\n"
"            : captured.method;\n"
"        const options = Object.assign({}, captured);\n"
"        delete options.api;\n"
"        delete options.apiName;\n"
"        delete options.data;\n"
"        delete options.method;\n"
"        delete options.usePost;\n"
"\n"
"        if (options.apiVersion === undefined && captured.v !== undefined) {\n"
"            options.apiVersion = captured.v;\n"
"        }\n"
"        if (options.type === undefined && captured.dataType !== undefined) {\n"
"            options.type = captured.dataType;\n"
"        }\n"
"\n"
"        const usePost = String(method || \"POST\").toUpperCase() === \"POST\";\n"
"        return request(usePost, api, data, options, executeIntervalInt);\n"
"    };\n"
"\n"
"    Mtop.requestData = function(api, data, options, method = \"POST\", delay = executeIntervalInt, all = false) {\n"
"        const usePost = String(method || \"POST\").toUpperCase() === \"POST\"\n"
"        const response = request(usePost, api, data, options, delay);\n"
"        if (!response?.ok) {\n"
"            const ret = Array.isArray(response?.ret) ? response.ret : [];\n"
"            const error = (response?.error || (ret.length > 0 ? ret.map(String).join(\"|\") : \"MTOP_ERROR\")) +\n"
"                \" \" + '' + (response.data ? JSON.stringify(response.data) : \"\");\n"
"            if (all) return error;\n"
"            throw new Error(error);\n"
"        }\n"
"        return response.data || {};\n"
"    };\n"
"})();\n";

/* ========================================================================= */
/* module loader                                                             */
/* ========================================================================= */

static JSModuleDef *xr_module_loader(JSContext *ctx, const char *module_name, void *opaque) {
    XRRun *rc = (XRRun *)opaque;
    if (!rc) return NULL;
    for (int i = 0; i < rc->nmods; i++) {
        if (strcmp(rc->mods[i].name, module_name) == 0) {
            JSValue v = JS_ReadObject(ctx, rc->mods[i].data, rc->mods[i].len,
                                      JS_READ_OBJ_BYTECODE | JS_READ_OBJ_REFERENCE);
            if (JS_IsException(v)) {
                JSValue e = JS_GetException(ctx);
                const char *s = JS_ToCString(ctx, e);
                xr_logf("[module] load failed %s: %s", module_name, s ? s : "?");
                if (s) JS_FreeCString(ctx, s);
                JS_FreeValue(ctx, e);
                return NULL;
            }
            if (JS_VALUE_GET_TAG(v) != JS_TAG_MODULE) {
                xr_logf("[module] %s is not a module bytecode", module_name);
                return NULL;
            }
            return JS_VALUE_GET_PTR(v);
        }
    }
    JS_ThrowReferenceError(ctx, "could not load module '%s'", module_name);
    return NULL;
}

/* ========================================================================= */
/* entry                                                                     */
/* ========================================================================= */

static void xr_rejection_tracker(JSContext *ctx, JSValueConst promise,
                                 JSValueConst reason, JS_BOOL is_handled, void *opaque) {
    (void)promise; (void)opaque;
    if (is_handled) return;
    const char *s = JS_ToCString(ctx, reason);
    JSValue st = JS_GetPropertyStr(ctx, reason, "stack");
    const char *stk = JS_ToCString(ctx, st);
    if (stk && *stk) xr_logf("[promise] unhandled rejection: %s\n%s", s ? s : "?", stk);
    else xr_logf("[promise] unhandled rejection: %s", s ? s : "?");
    if (stk) JS_FreeCString(ctx, stk);
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, st);
}

static char *xr_run_inner(JSContext *ctx, JSValue val, JSRuntime *rt) {
    if (JS_IsException(val)) return xr_exception_text(ctx);
    JSContext *ctx1 = NULL;
    for (int i = 0; i < 20000; i++) {
        int r = JS_ExecutePendingJob(rt, &ctx1);
        if (r < 0) return xr_exception_text(ctx1 ? ctx1 : ctx);
        if (r == 0) break;
    }
    if (JS_IsObject(val)) {
        JSPromiseStateEnum pst = JS_PromiseState(ctx, val);
        if (pst == JS_PROMISE_REJECTED) {
            JSValue res = JS_PromiseResult(ctx, val);
            const char *s = JS_ToCString(ctx, res);
            char *out = xs_asprintf("unhandled rejection: %s", s ? s : "?");
            if (s) JS_FreeCString(ctx, s);
            JS_FreeValue(ctx, res);
            return out;
        }
    }
    return NULL;
}

char *xr_qjs_run(const unsigned char *bytecode, unsigned int len,
                 const char *displayName, const char *tag,
                 int executeIntervalMs,
                 const XRHostOps *ops,
                 const XRModuleBlob *modules, int nModules) {
    if (!bytecode || len == 0 || !ops) return xs_strdup("xr_qjs_run: invalid args");

    XRRun rc;
    memset(&rc, 0, sizeof(rc));
    rc.ops = ops;
    rc.mods = modules;
    rc.nmods = nModules;
    rc.intervalMs = executeIntervalMs > 0 ? executeIntervalMs : 2000;
    g_run = &rc;

    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    rc.rt = rt; rc.ctx = ctx;
    char *errText = NULL;
    if (!rt || !ctx) {
        errText = xs_strdup("quickjs runtime alloc failed");
    } else {
        JS_SetMaxStackSize(rt, 4 * 1024 * 1024);
        JS_SetHostPromiseRejectionTracker(rt, xr_rejection_tracker, NULL);
        JS_SetContextOpaque(ctx, &rc);
        JS_SetModuleLoaderFunc(rt, NULL, xr_module_loader, &rc);
        xr_register_globals(ctx, displayName, tag, rc.intervalMs);

        JSValue pv = JS_Eval(ctx, kPreludeImport, strlen(kPreludeImport), "<xr-import>", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(pv)) errText = xr_exception_text(ctx);
        JS_FreeValue(ctx, pv);

        if (!errText) {
            pv = JS_Eval(ctx, kPreludeMtop, strlen(kPreludeMtop), "<xr-mtop>", JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(pv)) errText = xr_exception_text(ctx);
            JS_FreeValue(ctx, pv);
        }

        if (!errText) {
            JSValue obj = JS_ReadObject(ctx, bytecode, len, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_REFERENCE);
            if (JS_IsException(obj)) {
                errText = xr_exception_text(ctx);
            } else if (JS_ResolveModule(ctx, obj) < 0) {
                errText = xr_exception_text(ctx);
                JS_FreeValue(ctx, obj);
            } else {
                JSValue val = JS_EvalFunction(ctx, obj);
                errText = xr_run_inner(ctx, val, rt);
                JS_FreeValue(ctx, val);
            }
        }
    }

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    g_run = NULL;
    return errText;
}

char *xr_qjs_run_source(const char *source, const char *displayName, const char *tag,
                        int executeIntervalMs, const XRHostOps *ops,
                        const XRModuleBlob *modules, int nModules) {
    if (!source || !ops) return xs_strdup("xr_qjs_run_source: invalid args");

    XRRun rc;
    memset(&rc, 0, sizeof(rc));
    rc.ops = ops;
    rc.mods = modules;
    rc.nmods = nModules;
    rc.intervalMs = executeIntervalMs > 0 ? executeIntervalMs : 2000;
    g_run = &rc;

    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    rc.rt = rt; rc.ctx = ctx;
    char *errText = NULL;
    if (!rt || !ctx) {
        errText = xs_strdup("quickjs runtime alloc failed");
    } else {
        JS_SetMaxStackSize(rt, 4 * 1024 * 1024);
        JS_SetHostPromiseRejectionTracker(rt, xr_rejection_tracker, NULL);
        JS_SetContextOpaque(ctx, &rc);
        JS_SetModuleLoaderFunc(rt, NULL, xr_module_loader, &rc);
        xr_register_globals(ctx, displayName, tag, rc.intervalMs);

        JSValue pv = JS_Eval(ctx, kPreludeImport, strlen(kPreludeImport), "<xr-import>", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(pv)) errText = xr_exception_text(ctx);
        JS_FreeValue(ctx, pv);
        if (!errText) {
            pv = JS_Eval(ctx, kPreludeMtop, strlen(kPreludeMtop), "<xr-mtop>", JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(pv)) errText = xr_exception_text(ctx);
            JS_FreeValue(ctx, pv);
        }
        if (!errText) {
            JSValue val = JS_Eval(ctx, source, strlen(source), "<xr-timer-src>", JS_EVAL_TYPE_GLOBAL);
            errText = xr_run_inner(ctx, val, rt);
            JS_FreeValue(ctx, val);
        }
    }

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    g_run = NULL;
    return errText;
}
