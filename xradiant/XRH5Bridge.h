//
//  XRH5Bridge.h
//  Routes XRadiant JS requestString() calls through the host H5 page's `rpc` JSAPI
//  (same channel AntForestPort already uses for its hard-coded RPCs).
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface XRH5Bridge : NSObject

+ (instancetype)sharedBridge;

/// Synchronous RPC: builds `[{"handlerName":"rpc", ...}]`, flushes it into the bound
/// H5 bridge, waits for the response callback, returns the response body dict.
/// Returns nil on no bridge / timeout / (nothing captured).
- (nullable NSDictionary *)callRPC:(NSString *)operation
                       requestData:(nullable id)requestData
                           timeout:(NSTimeInterval)timeout;

/// Feed every response object seen by PortEntry's transformResponseData: hook.
- (void)handleIncomingResponse:(nullable id)value;

@end

NS_ASSUME_NONNULL_END
