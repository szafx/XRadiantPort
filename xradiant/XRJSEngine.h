//
//  XRJSEngine.h
//  Embedded QuickJS (fork, BC_VERSION 0x43) runner for XRadiant cloud bytecode scripts.
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef void (^XRJSEngineCompletion)(BOOL ok, NSString * _Nullable errorText, NSString * _Nullable logText);

@interface XRJSEngine : NSObject

+ (instancetype)sharedEngine;

/// Runs a decrypted XRadiant QuickJS bytecode payload (BC_VERSION 0x43).
/// Executes on an internal serial queue; completion is delivered on the main queue.
- (void)runBytecode:(NSData *)bytecode
           fileName:(NSString *)fileName
        displayName:(nullable NSString *)displayName
                tag:(nullable NSString *)tag
  executeIntervalMs:(int)executeIntervalMs
         completion:(nullable XRJSEngineCompletion)completion;

/// Runs the embedded AntOrchard.js (芭芭农场, task 278) cloud script with its module dependencies.
- (void)runAntOrchardWithCompletion:(nullable XRJSEngineCompletion)completion;

/// Runs a plain JS source string (SystemTimer deferred sources).
- (void)runSource:(NSString *)source
      displayName:(nullable NSString *)displayName
              tag:(nullable NSString *)tag
executeIntervalMs:(int)executeIntervalMs
       completion:(nullable XRJSEngineCompletion)completion;

/// Action-config accessors (backed by NSUserDefaults overrides + embedded 4.0.0 defaults).
+ (nullable NSString *)actionValueForId:(long)actionId;
+ (void)setActionValue:(nullable NSString *)value forId:(long)actionId;

/// Cloud-script switches (NSUserDefaults).
+ (BOOL)cloudScriptsEnabled;
+ (void)setCloudScriptsEnabled:(BOOL)enabled;

@end

NS_ASSUME_NONNULL_END
