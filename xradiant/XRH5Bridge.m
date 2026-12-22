//
//  XRH5Bridge.m
//

#import "XRH5Bridge.h"
#import "AntForestManager.h"

@interface XRPendingCall : NSObject
@property (nonatomic, strong) dispatch_semaphore_t sem;
@property (nonatomic, strong, nullable) id response;
@end
@implementation XRPendingCall
@end

@implementation XRH5Bridge {
    NSMutableDictionary<NSString *, XRPendingCall *> *_pending;
    NSLock *_lock;
    unsigned long long _seq;
}

+ (instancetype)sharedBridge {
    static XRH5Bridge *inst = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        inst = [[XRH5Bridge alloc] init];
    });
    return inst;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _pending = [NSMutableDictionary dictionary];
        _lock = [[NSLock alloc] init];
    }
    return self;
}

- (NSString *)nextCallbackId {
    unsigned long long s = __sync_add_and_fetch(&_seq, 1);
    unsigned int r = arc4random_uniform(100000);
    return [NSString stringWithFormat:@"xr_rpc_%llu_%u", s, r];
}

- (void)log:(NSString *)msg {
    NSLog(@"[XRPort][RPC] %@", msg);
    AntForestManager *m = [AntForestManager sharedInstance];
    if ([m respondsToSelector:@selector(recordStage:)]) {
        [m recordStage:msg];
    }
}

- (nullable NSDictionary *)callRPC:(NSString *)operation
                       requestData:(nullable id)requestData
                           timeout:(NSTimeInterval)timeout {
    AntForestManager *manager = [AntForestManager sharedInstance];
    id bridge = manager.jsBridge;
    if (!bridge) {
        [self log:[NSString stringWithFormat:@"callRPC %@ 跳过：jsBridge 为空（还没打开森林首页？）", operation]];
        return nil;
    }

    NSString *cbId = [self nextCallbackId];
    id rd = requestData ?: @[];
    if (![NSJSONSerialization isValidJSONObject:rd]) {
        rd = @[];
    }
    NSDictionary *data = @{
        @"operationType": operation ?: @"",
        @"showError": @NO,
        @"showLoading": @NO,
        @"requestData": rd,
        @"getResponse": @YES,
    };
    NSDictionary *msg = @{
        @"handlerName": @"rpc",
        @"data": data,
        @"callbackId": cbId,
    };
    NSError *err = nil;
    NSData *json = [NSJSONSerialization dataWithJSONObject:@[msg] options:0 error:&err];
    if (!json) {
        [self log:[NSString stringWithFormat:@"callRPC %@ 消息序列化失败: %@", operation, err]];
        return nil;
    }
    NSString *msgStr = [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];

    XRPendingCall *p = [[XRPendingCall alloc] init];
    p.sem = dispatch_semaphore_create(0);
    [_lock lock];
    _pending[cbId] = p;
    [_lock unlock];

    NSString *url = nil;
    if ([manager respondsToSelector:@selector(effectiveUrlForBridge:)]) {
        url = [manager effectiveUrlForBridge:bridge];
    }
    if (!url.length) {
        url = @"https://render.alipay.com/p/yuyan/180020010001247580/home.html?__webview_options__=bc%3D3194732";
    }
    [manager safeFlushBridge:bridge message:msgStr url:url];

    NSTimeInterval t = timeout > 0 ? timeout : 20.0;
    long wr = dispatch_semaphore_wait(p.sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(t * NSEC_PER_SEC)));

    [_lock lock];
    [_pending removeObjectForKey:cbId];
    [_lock unlock];

    if (wr != 0) {
        [self log:[NSString stringWithFormat:@"callRPC %@ 超时(%.0fs) cb=%@", operation, t, cbId]];
        return nil;
    }
    id resp = p.response;
    if ([resp isKindOfClass:NSDictionary.class]) {
        return resp;
    }
    if ([resp isKindOfClass:NSString.class]) {
        id parsed = [NSJSONSerialization JSONObjectWithData:[(NSString *)resp dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
        if ([parsed isKindOfClass:NSDictionary.class]) return parsed;
    }
    return nil;
}

- (void)handleIncomingResponse:(id)value {
    if (!value) return;

    NSDictionary *dict = nil;
    if ([value isKindOfClass:NSDictionary.class]) {
        dict = value;
    } else if ([value isKindOfClass:NSString.class]) {
        id parsed = [NSJSONSerialization JSONObjectWithData:[(NSString *)value dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
        if ([parsed isKindOfClass:NSDictionary.class]) dict = parsed;
    }
    if (!dict) return;

    NSString *respId = nil;
    for (NSString *k in @[@"responseId", @"callbackId", @"id"]) {
        id v = dict[k];
        if ([v isKindOfClass:NSString.class] && [(NSString *)v length]) {
            respId = (NSString *)v;
            break;
        }
    }
    if (![respId hasPrefix:@"xr_rpc_"]) return;

    id payload = nil;
    id rd = dict[@"resData"];
    if ([rd isKindOfClass:NSDictionary.class] || [rd isKindOfClass:NSArray.class]) {
        payload = rd;
    }
    if (!payload) {
        id dv = dict[@"data"];
        if ([dv isKindOfClass:NSDictionary.class] || [dv isKindOfClass:NSArray.class]) payload = dv;
    }
    if (!payload) payload = dict;

    XRPendingCall *p = nil;
    [_lock lock];
    p = _pending[respId];
    [_lock unlock];
    if (!p) return;
    p.response = payload;
    if (p.sem) dispatch_semaphore_signal(p.sem);
}

@end
