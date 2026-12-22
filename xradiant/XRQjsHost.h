//
//  XRQjsHost.h
//  XRadiantPort — portable host for the XRadiant cloud JS runtime (QuickJS bytecode).
//
//  The whole JS-facing API surface (requestString family, Log, BaseHook, TaskRecord,
//  Extensions, Http, Mtop, SystemTimer, ...) is implemented in XRQjsHost.c so the
//  same code runs on iOS (via XRJSEngine.m callbacks) and in the Windows test host.
//

#ifndef XRQJSHOST_H
#define XRQJSHOST_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One embedded QuickJS bytecode module (e.g. "GameTask.js"). */
typedef struct XRModuleBlob {
    const char *name;
    const unsigned char *data;
    unsigned int len;
} XRModuleBlob;

/*
 * Platform callbacks. All char* returns are malloc'ed buffers owned by the caller
 * (the runtime frees them with free()).
 */
typedef struct XRHostOps {
    void *ud;

    /* requestString core: op + requestData JSON text -> response JSON text or NULL */
    char *(*rpc)(void *ud, const char *op, const char *requestDataJson);

    /* Mtop.__requestStructured: returns JSON text {"ok":bool,"data":..,"ret":[..],"error":".."} or NULL */
    char *(*mtop)(void *ud, const char *api, const char *dataText, int usePost,
                  const char *optionsText, long delayMs);

    /*
     * Generic HTTP. Returns response body text (malloc) or NULL.
     * status / headersJson / setCookiesJson may be NULL; when non-NULL receive malloc'ed data.
     */
    char *(*http)(void *ud, const char *method, const char *url, const char *body,
                  const char *headersJson, long *outStatus,
                  char **outHeadersJson, char **outSetCookiesJson);

    /* configuration ("user actions"): value string (malloc) or NULL when unset. */
    char *(*configGet)(void *ud, long actionId);
    void  (*configSet)(void *ud, long actionId, const char *value);

    /* key/value persistence (TaskRecord, Extensions, Statistics, RuntimeInfo, ...). */
    char *(*kvGet)(void *ud, const char *ns, const char *key);
    void  (*kvSet)(void *ud, const char *ns, const char *key, const char *value);

    void (*log)(void *ud, const char *line);
    void (*notify)(void *ud, const char *text, const char *url);

    /* optional: returns malloc'ed auth code for appId (or NULL). */
    char *(*authCode)(void *ud, const char *appId);

    /* optional: returns malloc'ed friend nickname for userId (or NULL). */
    char *(*friendName)(void *ud, const char *userId);

    /* identity / host info (may be NULL / 0). */
    const char *userId;
    const char *userName;
    const char *hostVersionName;
    int isRealName;
    int isUserLarge;
} XRHostOps;

/*
 * Run one QuickJS bytecode file (module or script) to completion.
 *   bytecode/len  : decrypted .qbc bytes
 *   displayName   : task display name used by scripts (e.g. "芭芭农场")
 *   tag           : optional tag
 *   executeIntervalMs : interval used as default request sleep (global executeIntervalInt)
 *   ops           : host callbacks
 *   modules       : bytecode modules resolvable through dynamic import()
 * Returns NULL on success; otherwise a malloc'ed error text (caller frees).
 */
char *xr_qjs_run(const unsigned char *bytecode, unsigned int len,
                 const char *displayName, const char *tag,
                 int executeIntervalMs,
                 const XRHostOps *ops,
                 const XRModuleBlob *modules, int nModules);

/* Run a plain JS source string (used for SystemTimer deferred sources). */
char *xr_qjs_run_source(const char *source, const char *displayName, const char *tag,
                        int executeIntervalMs, const XRHostOps *ops,
                        const XRModuleBlob *modules, int nModules);

#ifdef __cplusplus
}
#endif

#endif /* XRQJSHOST_H */
