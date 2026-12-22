//
//  XRConfigPanel.m
//  XRadiantPort — settings page for the XRadiant cloud script runtime (芭芭农场).
//

#import "XRConfigPanel.h"
#import "XRJSEngine.h"
#import "XRPort.h"
#import "XRCloudClient.h"

@implementation XRConfigPanel {
    UIScrollView *_scroll;
    UIStackView *_stack;
    UILabel *_lastRunLabel;
    UITextView *_logView;
    UIButton *_syncButton;
    UIButton *_reloginButton;
    UILabel *_cloudLabel;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"XRadiant 云端脚本";
    self.view.backgroundColor = UIColor.systemGroupedBackgroundColor;

    _scroll = [[UIScrollView alloc] init];
    _scroll.translatesAutoresizingMaskIntoConstraints = NO;
    _scroll.alwaysBounceVertical = YES;
    [self.view addSubview:_scroll];
    [NSLayoutConstraint activateConstraints:@[
        [_scroll.topAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor],
        [_scroll.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
        [_scroll.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
        [_scroll.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    ]];

    _stack = [[UIStackView alloc] init];
    _stack.axis = UILayoutConstraintAxisVertical;
    _stack.spacing = 12;
    _stack.alignment = UIStackViewAlignmentFill;
    _stack.translatesAutoresizingMaskIntoConstraints = NO;
    [_scroll addSubview:_stack];
    [NSLayoutConstraint activateConstraints:@[
        [_stack.topAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.topAnchor constant:16],
        [_stack.bottomAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.bottomAnchor constant:-24],
        [_stack.leadingAnchor constraintEqualToAnchor:_scroll.frameLayoutGuide.leadingAnchor constant:16],
        [_stack.trailingAnchor constraintEqualToAnchor:_scroll.frameLayoutGuide.trailingAnchor constant:-16],
    ]];

    /* -------- section 1: 云端脚本 -------- */
    UISwitch *cloudSwitch = [[UISwitch alloc] init];
    cloudSwitch.on = [XRJSEngine cloudScriptsEnabled];
    [cloudSwitch addTarget:self action:@selector(onCloudSwitchChanged:) forControlEvents:UIControlEventValueChanged];
    UIView *cloudRow = [self makeRowWithTitle:@"运行云端脚本（芭芭农场）"
                                       detail:@"进入森林首页后自动执行 AntOrchard.js 完整任务（施肥/收获/果园任务/福利/金豆等），之后每 30 分钟复查一次"
                                      control:cloudSwitch];

    UIButton *runBtn = [UIButton buttonWithType:UIButtonTypeSystem];
    [runBtn setTitle:@"立即运行" forState:UIControlStateNormal];
    runBtn.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
    runBtn.backgroundColor = [UIColor colorWithRed:0.07 green:0.31 blue:0.18 alpha:1.0];
    [runBtn setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    runBtn.layer.cornerRadius = 8;
    runBtn.contentEdgeInsets = UIEdgeInsetsMake(6, 14, 6, 14);
    [runBtn addTarget:self action:@selector(runNow) forControlEvents:UIControlEventTouchUpInside];
    [runBtn setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIView *runRow = [self makeRowWithTitle:@"手动触发一次"
                                     detail:@"需先打开过森林首页（jsBridge 已就绪）"
                                    control:runBtn];

    _lastRunLabel = [[UILabel alloc] init];
    _lastRunLabel.font = [UIFont systemFontOfSize:13];
    _lastRunLabel.textColor = UIColor.secondaryLabelColor;
    _lastRunLabel.numberOfLines = 0;
    [_stack addArrangedSubview:[self makeCardWithRows:@[cloudRow, runRow]]];

    UIStackView *statusCard = [[UIStackView alloc] initWithArrangedSubviews:@[_lastRunLabel]];
    statusCard.axis = UILayoutConstraintAxisVertical;
    statusCard.spacing = 6;
    statusCard.layoutMargins = UIEdgeInsetsMake(12, 16, 12, 16);
    statusCard.layoutMarginsRelativeArrangement = YES;
    statusCard.backgroundColor = UIColor.systemBackgroundColor;
    statusCard.layer.cornerRadius = 16;
    [_stack addArrangedSubview:statusCard];

    /* -------- section 2: 芭芭农场 参数 -------- */
    UILabel *paramsHeader = [[UILabel alloc] init];
    paramsHeader.text = @"芭芭农场 · 云端脚本参数（对应 XRadiant 4.0.0 的「农场」功能页）";
    paramsHeader.font = [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold];
    paramsHeader.textColor = UIColor.secondaryLabelColor;
    paramsHeader.numberOfLines = 0;
    [_stack addArrangedSubview:paramsHeader];

    UIView *fertilizeRow = [self makeTextFieldRowWithTitle:@"施肥次数"
                                                   detail:@"「施肥次数」：200 次时默认施肥 204 次（上限 200）"
                                                 actionId:50002
                                            keyboardType:UIKeyboardTypeNumberPad];
    UIView *yebRow = [self makeSwitchRowWithTitle:@"余额宝种树"
                                           detail:@"余额宝施肥 / 余额宝树能量领取"
                                         actionId:50004];
    UIView *goldenRow = [self makeSwitchRowWithTitle:@"金豆夺宝"
                                              detail:@"金豆签到、金豆兑换肥料、金猫矿工、财运签等（零消耗，不换豆）"
                                            actionId:50013];
    UIView *exchangeRow = [self makeTextFieldRowWithTitle:@"肥料兑换金豆"
                                                   detail:@"消耗多少克肥料兑换金豆（最多 10 万）"
                                                 actionId:50014
                                            keyboardType:UIKeyboardTypeNumberPad];
    UIView *teamRow = [self makeSwitchRowWithTitle:@"合种组队"
                                            detail:@"自动创建/加入队伍（需要门户组队分享支持；iOS 端当前无服务端，建议保持关闭）"
                                          actionId:50017];
    UIView *autoSeedRow = [self makeSwitchRowWithTitle:@"自动换种"
                                                detail:@"先种 30 档的到 12 级 30% 时自动换种成 20 档"
                                              actionId:50019];
    [_stack addArrangedSubview:[self makeCardWithRows:@[fertilizeRow, yebRow, goldenRow, exchangeRow, teamRow, autoSeedRow]]];

    /* -------- section 3: 云端在线更新 -------- */
    UILabel *cloudHeader = [[UILabel alloc] init];
    cloudHeader.text = @"云端脚本在线更新（XRadiant 服务器）";
    cloudHeader.font = [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold];
    cloudHeader.textColor = UIColor.secondaryLabelColor;
    cloudHeader.numberOfLines = 0;
    [_stack addArrangedSubview:cloudHeader];

    _syncButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_syncButton setTitle:@"从云端更新脚本" forState:UIControlStateNormal];
    _syncButton.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
    _syncButton.backgroundColor = [UIColor colorWithRed:0.07 green:0.31 blue:0.18 alpha:1.0];
    [_syncButton setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    _syncButton.layer.cornerRadius = 8;
    _syncButton.contentEdgeInsets = UIEdgeInsetsMake(6, 14, 6, 14);
    [_syncButton addTarget:self action:@selector(syncFromCloud) forControlEvents:UIControlEventTouchUpInside];
    [_syncButton setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIView *syncRow = [self makeRowWithTitle:@"更新云端脚本"
                                      detail:@"通过 XR 云端协议（X-Wing 握手）拉取最新脚本并解密缓存；之后运行自动用新版本"
                                     control:_syncButton];
    _reloginButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_reloginButton setTitle:@"重新登录" forState:UIControlStateNormal];
    _reloginButton.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
    [_reloginButton addTarget:self action:@selector(reloginFromCloud) forControlEvents:UIControlEventTouchUpInside];
    [_reloginButton setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIView *reloginRow = [self makeRowWithTitle:@"重新登录（cap 验证）"
                                        detail:@"refreshToken 失效时用：隐藏 WebView 解 cap 验证码后 loginNew 拿新 token"
                                       control:_reloginButton];
    [_stack addArrangedSubview:[self makeCardWithRows:@[syncRow, reloginRow]]];

    _cloudLabel = [[UILabel alloc] init];
    _cloudLabel.font = [UIFont systemFontOfSize:13];
    _cloudLabel.textColor = UIColor.secondaryLabelColor;
    _cloudLabel.numberOfLines = 0;
    UIStackView *cloudCard = [[UIStackView alloc] initWithArrangedSubviews:@[_cloudLabel]];
    cloudCard.axis = UILayoutConstraintAxisVertical;
    cloudCard.layoutMargins = UIEdgeInsetsMake(12, 16, 12, 16);
    cloudCard.layoutMarginsRelativeArrangement = YES;
    cloudCard.backgroundColor = UIColor.systemBackgroundColor;
    cloudCard.layer.cornerRadius = 16;
    [_stack addArrangedSubview:cloudCard];
}

- (void)syncFromCloud {
    _syncButton.enabled = NO;
    [_syncButton setTitle:@"更新中…" forState:UIControlStateNormal];
    _cloudLabel.text = @"正在连接 XRadiant 云端并拉取脚本…";
    __weak typeof(self) weakSelf = self;
    [[XRCloudClient sharedClient] syncScriptsWithCompletion:^(BOOL ok, NSString * _Nullable msg) {
        XRConfigPanel *ss = weakSelf;
        if (!ss) return;
        ss->_syncButton.enabled = YES;
        [ss->_syncButton setTitle:@"从云端更新脚本" forState:UIControlStateNormal];
        ss->_cloudLabel.text = [NSString stringWithFormat:@"%@（%@）", msg ?: @"", ok ? @"成功" : @"未全部成功"];
    }];
}

- (void)reloginFromCloud {
    _reloginButton.enabled = NO;
    [_reloginButton setTitle:@"验证中…" forState:UIControlStateNormal];
    _cloudLabel.text = @"正在打开 cap 验证（隐藏 WebView）…";
    __weak typeof(self) weakSelf = self;
    [[XRCloudClient sharedClient] reloginWithCompletion:^(BOOL ok, NSString * _Nullable msg) {
        XRConfigPanel *ss = weakSelf;
        if (!ss) return;
        ss->_reloginButton.enabled = YES;
        [ss->_reloginButton setTitle:@"重新登录" forState:UIControlStateNormal];
        ss->_cloudLabel.text = [NSString stringWithFormat:@"%@；%@", msg ?: @"", [ss cloudStatusText]];
    }];
}

- (NSString *)cloudStatusText {
    XRCloudClient *c = [XRCloudClient sharedClient];
    NSString *sync = [c lastSyncSummary];
    return [NSString stringWithFormat:@"%@；%@", [c credentialStatusText], sync.length ? sync : @"尚未从云端更新（当前使用内置脚本）"];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self refreshStatus];
}

- (void)refreshStatus {
    NSString *sum = XRPortLastRunSummary();
    _lastRunLabel.text = sum.length ? sum : @"尚未运行过";
    if (_cloudLabel) _cloudLabel.text = [self cloudStatusText];
}

/* ---------- builders ---------- */

- (UIView *)makeCardWithRows:(NSArray<UIView *> *)rows {
    UIView *card = [[UIView alloc] init];
    card.backgroundColor = UIColor.systemBackgroundColor;
    card.layer.cornerRadius = 16;
    card.translatesAutoresizingMaskIntoConstraints = NO;
    UIStackView *sv = [[UIStackView alloc] initWithArrangedSubviews:rows];
    sv.axis = UILayoutConstraintAxisVertical;
    sv.spacing = 4;
    sv.translatesAutoresizingMaskIntoConstraints = NO;
    [card addSubview:sv];
    [NSLayoutConstraint activateConstraints:@[
        [sv.topAnchor constraintEqualToAnchor:card.topAnchor constant:8],
        [sv.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-8],
        [sv.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16],
        [sv.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16],
    ]];
    return card;
}

- (UIView *)makeRowWithTitle:(NSString *)title detail:(NSString *)detail control:(nullable UIView *)control {
    UILabel *t = [[UILabel alloc] init];
    t.text = title;
    t.font = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold];
    t.numberOfLines = 1;
    UIStackView *tv = [[UIStackView alloc] init];
    tv.axis = UILayoutConstraintAxisVertical;
    tv.spacing = 2;
    tv.alignment = UIStackViewAlignmentLeading;
    [tv addArrangedSubview:t];
    if (detail.length) {
        UILabel *d = [[UILabel alloc] init];
        d.text = detail;
        d.font = [UIFont systemFontOfSize:11];
        d.textColor = UIColor.secondaryLabelColor;
        d.numberOfLines = 2;
        [tv addArrangedSubview:d];
    }
    tv.translatesAutoresizingMaskIntoConstraints = NO;
    [tv setContentCompressionResistancePriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];

    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[tv]];
    row.axis = UILayoutConstraintAxisHorizontal;
    row.alignment = UIStackViewAlignmentCenter;
    row.spacing = 10;
    if (control) [row addArrangedSubview:control];
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [row.heightAnchor constraintGreaterThanOrEqualToConstant:50].active = YES;
    return row;
}

- (UIView *)makeSwitchRowWithTitle:(NSString *)title detail:(NSString *)detail actionId:(long)actionId {
    UISwitch *sw = [[UISwitch alloc] init];
    NSString *v = [XRJSEngine actionValueForId:actionId];
    sw.on = ([v isEqualToString:@"true"] || [v isEqualToString:@"1"]);
    sw.tag = (NSInteger)actionId;
    [sw addTarget:self action:@selector(onSwitchChanged:) forControlEvents:UIControlEventValueChanged];
    [sw setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    return [self makeRowWithTitle:title detail:detail control:sw];
}

- (UIView *)makeTextFieldRowWithTitle:(NSString *)title detail:(NSString *)detail actionId:(long)actionId keyboardType:(UIKeyboardType)keyboardType {
    UITextField *tf = [[UITextField alloc] init];
    tf.text = [XRJSEngine actionValueForId:actionId] ?: @"";
    tf.font = [UIFont systemFontOfSize:14];
    tf.textAlignment = NSTextAlignmentRight;
    tf.borderStyle = UITextBorderStyleRoundedRect;
    tf.keyboardType = keyboardType;
    tf.tag = (NSInteger)actionId;
    tf.translatesAutoresizingMaskIntoConstraints = NO;
    [tf.widthAnchor constraintEqualToConstant:96].active = YES;
    [tf.heightAnchor constraintEqualToConstant:34].active = YES;
    [tf addTarget:self action:@selector(onFieldChanged:) forControlEvents:UIControlEventEditingDidEnd | UIControlEventEditingDidEndOnExit];
    return [self makeRowWithTitle:title detail:detail control:tf];
}

/* ---------- actions ---------- */

- (void)onCloudSwitchChanged:(UISwitch *)sw {
    [XRJSEngine setCloudScriptsEnabled:sw.isOn];
}

- (void)onSwitchChanged:(UISwitch *)sw {
    [XRJSEngine setActionValue:(sw.isOn ? @"true" : @"false") forId:(long)sw.tag];
}

- (void)onFieldChanged:(UITextField *)tf {
    NSString *t = [tf.text stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    [XRJSEngine setActionValue:(t.length ? t : nil) forId:(long)tf.tag];
}

- (void)runNow {
    XRPortRunNow();
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.6 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [weakSelf refreshStatus];
    });
}

@end
