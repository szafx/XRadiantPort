//
//  XRCloudClient.h
//  XRadiantPort — XRadiant cloud protocol client (X-Wing session handshake, v2 signed
//  requests, two-layer script payload decryption, refresh-token maintenance).
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef void (^XRCloudSyncCompletion)(BOOL ok, NSString * _Nullable message);

@interface XRCloudClient : NSObject

+ (instancetype)sharedClient;

/// Always YES when bootstrap credentials exist.
- (BOOL)hasCredentials;

/// Clears stored (refreshed) credentials, falling back to the embedded bootstrap pair.
- (void)resetCredentials;

/// Full re-login fallback: solves the Cap captcha in a hidden WKWebView, calls loginNew
/// with the embedded account, then stores the fresh token + refreshToken. Completion on main queue.
- (void)reloginWithCompletion:(nullable XRCloudSyncCompletion)completion;

/// Keeps the refresh chain alive: if the last token rotation is older than
/// `xr.cloud.proactiveHours` (default 12h), rotates the refreshToken now in the background.
/// Safe to call from any thread and as often as you like (no-op when not due / already in flight).
- (void)proactiveRefreshIfDueWithCompletion:(nullable void (^)(BOOL refreshed, BOOL ok, NSString * _Nullable message))completion;

/// Pulls /app/task/list and downloads+decrypts every script/module payload into the local
/// cache (NSDocumentDirectory/xradiant-scripts). Completion is delivered on the main queue.
- (void)syncScriptsWithCompletion:(nullable XRCloudSyncCompletion)completion;

/// Latest downloaded bytecode for a script name (e.g. "AntOrchard.js"), or nil.
- (nullable NSData *)localScriptNamed:(NSString *)name;

/// Downloaded revision for the named script, or nil.
- (nullable NSString *)localRevisionForScriptNamed:(NSString *)name;

/// Human-readable summary of the last sync (time + count), or nil.
- (nullable NSString *)lastSyncSummary;

/// Current token expiry note for the UI (e.g. "凭据已配置").
- (NSString *)credentialStatusText;

@end

NS_ASSUME_NONNULL_END
