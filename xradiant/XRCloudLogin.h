//
//  XRCloudLogin.h — hidden WKWebView runner for the Cap captcha widget.
//  Used by XRCloudClient relogin (loginNew needs a capToken, whose redeem requires
//  the browser-side instrumentation check — so we run the official widget page in WKWebView).
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface XRCloudLogin : NSObject

/// Runs the Cap widget in a hidden WKWebView against the given cap endpoint
/// (e.g. https://xrnt.080866.xyz/prod-api/cap/). Completion is delivered on the main queue.
+ (void)requestCapTokenForEndpoint:(NSString *)capEndpoint
                        completion:(void (^)(NSString * _Nullable capToken, NSString * _Nullable error))completion;

@end

NS_ASSUME_NONNULL_END
