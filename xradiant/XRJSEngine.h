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
         completion:(XRJSEngineCompletion)completion;

@end

NS_ASSUME_NONNULL_END
