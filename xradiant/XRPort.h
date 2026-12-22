//
//  XRPort.h
//  XRadiantPort — XRadiant cloud JS script runtime for iOS (on top of AntForestPort H5 bridge)
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

#ifdef __cplusplus
extern "C" {
#endif

/// Called once from PortEntry constructor: installs the XR script hooks (idempotent).
void XRPortInstallIfNeeded(void);

/// Called at the very beginning of every bridge transformResponseData: — routes
/// XR-prefixed RPC responses back to the waiting script call.
void XRPortHandleResponse(id _Nullable value);

/// Called from the _doFlushMessageQueue hook (currently informational only).
void XRPortOnBridgeFlush(id _Nullable bridge, id _Nullable url);

/// Manually run the cloud farm script (AntOrchard.js) right now.
void XRPortRunNow(void);

/// Last-run summary / log tail for the settings UI.
NSString * _Nullable XRPortLastRunSummary(void);
NSString * _Nullable XRPortLastRunLogTail(void);

#ifdef __cplusplus
}
#endif

NS_ASSUME_NONNULL_END
