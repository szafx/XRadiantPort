//
//  win_host.c — Windows test host for xradiant/XRQjsHost.c
//
//  Build (MSYS2 MinGW gcc):
//    gcc -O1 -w -I ../../third_party/quickjs -I ../../xradiant win_host.c \
//        ../../xradiant/XRQjsHost.c quickjs.o libregexp.o libunicode.o cutils.o libbf.o -o win_host.exe
//
//  Usage: win_host.exe <script.qbc> <moduleDir>
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XRQjsHost.h"

/* ---------------- tiny string map (kv + config) ---------------- */
typedef struct KV { char *k; char *v; struct KV *next; } KV;
static KV *g_kv = NULL;
static KV *g_conf = NULL;

static const char *kv_find(KV *m, const char *k) {
    for (KV *p = m; p; p = p->next) if (strcmp(p->k, k) == 0) return p->v;
    return NULL;
}
static void kv_put(KV **m, const char *k, const char *v) {
    for (KV *p = *m; p; p = p->next) {
        if (strcmp(p->k, k) == 0) { free(p->v); p->v = strdup(v ? v : ""); return; }
    }
    KV *n = (KV *)calloc(1, sizeof(KV));
    n->k = strdup(k); n->v = strdup(v ? v : "");
    n->next = *m; *m = n;
}
static char *mkkey(const char *ns, const char *key) {
    char buf[512]; snprintf(buf, sizeof(buf), "%s/%s", ns, key); return strdup(buf);
}

static char *host_kv_get(void *ud, const char *ns, const char *key) {
    (void)ud;
    char *k = mkkey(ns, key);
    const char *v = kv_find(g_kv, k);
    free(k);
    return v ? strdup(v) : NULL;
}
static void host_kv_set(void *ud, const char *ns, const char *key, const char *value) {
    (void)ud;
    char *k = mkkey(ns, key);
    kv_put(&g_kv, k, value);
    free(k);
}

static char *host_config_get(void *ud, long aid) {
    (void)ud;
    char k[32]; snprintf(k, sizeof(k), "%ld", aid);
    const char *v = kv_find(g_conf, k);
    return v ? strdup(v) : NULL;
}
static void host_config_set(void *ud, long aid, const char *value) {
    (void)ud;
    char k[32]; snprintf(k, sizeof(k), "%ld", aid);
    kv_put(&g_conf, k, value);
    printf("[config] set %ld=%s\n", aid, value ? value : "(null)");
}

static void host_log(void *ud, const char *line) {
    (void)ud;
    printf("%s\n", line);
    fflush(stdout);
}

/* ---------------- mock rpc ---------------- */
static char *host_rpc(void *ud, const char *op, const char *dataJson) {
    (void)ud;
    printf("[rpc] %s  data=%s\n", op, dataJson ? dataJson : "");
    fflush(stdout);
    if (strcmp(op, "com.alipay.antfarm.orchardIndex") == 0) {
        /* minimal orchard state */
        const char *resp =
            "{"
            "\"success\":true,"
            "\"userOpenOrchard\":true,"
            "\"orchardRightsInfo\":{\"activityId\":\"\"},"
            "\"taobaoData\":{\"gameInfo\":{\"accountInfo\":{\"happyPoint\":\"100\",\"wateringCost\":\"10\",\"wateringLeftTimes\":\"3\"},"
            "\"plantInfo\":{\"canExchange\":false,\"seedStage\":{\"stageLevel\":5,\"totalValue\":50000,\"seedSubTitle\":\"\",\"seedName\":\"x\",\"seedValueNum\":20}}}}}";
        return strdup(resp);
    }
    if (strcmp(op, "com.alipay.antorchard.indexFeeds") == 0) {
        return strdup("{\"success\":true,\"feedsInfoList\":[]}");
    }
    if (strcmp(op, "com.alipay.antorchard.querySubplotsActivity") == 0) {
        return strdup("{\"success\":true}");
    }
    return strdup("{\"success\":true}");
}

static char *host_mtop(void *ud, const char *api, const char *dataText, int usePost,
                       const char *optionsText, long delayMs) {
    (void)ud; (void)delayMs; (void)optionsText;
    printf("[mtop] %s post=%d data=%s\n", api, usePost, dataText ? dataText : "");
    fflush(stdout);
    return strdup("{\"ok\":true,\"data\":{}}");
}

static char *host_http(void *ud, const char *method, const char *url, const char *body,
                       const char *headersJson, long *outStatus,
                       char **outHeadersJson, char **outSetCookiesJson) {
    (void)ud; (void)headersJson;
    printf("[http] %s %s body=%s\n", method, url, body ? body : "");
    if (outStatus) *outStatus = 200;
    if (outHeadersJson) *outHeadersJson = strdup("{}");
    if (outSetCookiesJson) *outSetCookiesJson = strdup("[]");
    return strdup("{\"code\":0}");
}

static char *host_friend_name(void *ud, const char *userId) {
    (void)ud;
    return strdup(userId ? userId : "");
}
static char *host_auth_code(void *ud, const char *appId) {
    (void)ud; (void)appId;
    return NULL;
}
static void host_notify(void *ud, const char *text, const char *url) {
    (void)ud;
    printf("[notify] %s %s\n", text ? text : "", url ? url : "");
}

static unsigned char *readfile(const char *path, size_t *plen) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return NULL; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = (unsigned char *)malloc(n ? (size_t)n : 1);
    size_t rd = fread(b, 1, (size_t)n, f); (void)rd;
    fclose(f); *plen = (size_t)n; return b;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <script.qbc> <moduleDir>\n", argv[0]); return 1; }
    const char *scriptPath = argv[1];
    const char *modDir = argv[2];

    static const char *modNames[] = {
        "GameTask.js", "AlipayThirdJumpTask.js", "AssistTask.js", "UnsupportedRpcTask.js"
    };
    XRModuleBlob mods[4];
    int nmods = 0;
    for (int i = 0; i < 4; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", modDir, modNames[i]);
        /* try .js.qbc name */
        char path2[1024];
        snprintf(path2, sizeof(path2), "%s/%s.qbc", modDir, modNames[i]);
        size_t len = 0;
        unsigned char *data = readfile(path2, &len);
        if (!data) data = readfile(path, &len);
        if (!data) continue;
        mods[nmods].name = modNames[i];
        mods[nmods].data = data;
        mods[nmods].len = (unsigned int)len;
        nmods++;
    }

    /* config defaults (user actions) */
    kv_put(&g_conf, "50002", "200");  /* 施肥次数 */
    kv_put(&g_conf, "50004", "false"); /* 余额宝种树 */
    kv_put(&g_conf, "50013", "false"); /* 金豆夺宝 */
    kv_put(&g_conf, "50017", "false"); /* 合种组队 */
    kv_put(&g_conf, "50019", "false"); /* 自动换种 */

    XRHostOps ops;
    memset(&ops, 0, sizeof(ops));
    ops.rpc = host_rpc;
    ops.mtop = host_mtop;
    ops.http = host_http;
    ops.configGet = host_config_get;
    ops.configSet = host_config_set;
    ops.kvGet = host_kv_get;
    ops.kvSet = host_kv_set;
    ops.log = host_log;
    ops.notify = host_notify;
    ops.authCode = host_auth_code;
    ops.friendName = host_friend_name;
    ops.userId = "2088000000000001";
    ops.userName = "tester";
    ops.hostVersionName = "10.9.0";
    ops.isRealName = 1;
    ops.isUserLarge = 0;

    size_t slen = 0;
    unsigned char *sdata = readfile(scriptPath, &slen);
    if (!sdata) return 1;

    char *err = xr_qjs_run(sdata, (unsigned int)slen, "芭芭农场", "farm", 50, &ops, mods, nmods);
    if (err) { fprintf(stderr, "ERROR: %s\n", err); free(err); return 2; }
    fprintf(stderr, "done.\n");
    return 0;
}
