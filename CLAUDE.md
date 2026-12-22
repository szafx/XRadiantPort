# CLAUDE.md — XRadiantPort (iOS)

- **目标**：在 AntForestTrollFools（H5 rpc 桥）基础上，给 iOS 支付宝加上 XRadiant 云端 JS 脚本（QuickJS 字节码）运行时。
- **上游**：fork of walt-chenp/AntForestTrollFools（MIT）。本仓库 main = 上游 v3.3.2 + `xradiant/` 模块。
- **数据源/协议**：脚本来自 XRadiant 4.0.0 云端（协议还原见 `研发/加密与逆向/XRadiant脚本库_4.0.0/README.md`）；本仓库不连服务器，脚本内嵌/由调用方喂入。
- **交付物**：GitHub Release `v0.3.3`（https://github.com/szafx/XRadiantPort/releases）里两个 dylib（iOS15+/iOS14，arm64+arm64e）。
- **构建管线**：push main → GitHub Actions `.github/workflows/build.yml`（runner **macos-15-intel**；macos-14 已退役、macos-13 已退役、macos-15 是 arm64）→ `make all` → artifact `XRadiantPort-dylib` + Release 手动上传。
- **架构（v0.2.0 完整运行时）**：
  - `xradiant/XRQjsHost.{h,c}` —— 纯 C 的 XRadiant JS 运行时宿主（与 Windows 测试宿主共用）。完整 API 面：requestString 家族（strict/lenient 语义）、TaskRecord（持久化）、Extensions、Statistics、RuntimeInfo、TeamOperationCache、BaseHook/baseHook（Action 配置）、Http、HttpSettings、Mtop（__requestStructured）、BaseTaskRpcCall、SystemTimer（到点任务落 kv）、DateUtil、UrlUtils、RandomUtil、Base64、md5Encode、uuid、sleep、getServerTime、Log、NotificationUtil 等；内置 JS 模块加载器（`JS_SetModuleLoaderFunc`，动态 import）+ 官方 safeImport/safeRun 与 Mtop 两个 JS prelude。
  - `xradiant/XRJSEngine.{h,m}` —— ObjC 宿主回调：H5 rpc 桥（XRH5Bridge）、h5api.m.taobao.com mtop（upstream 同款 md5 签名 + `_m_h5_tk` cookie 重试）、NSURLSession 同步 HTTP、NSUserDefaults 存配置与 KV。API：`runAntOrchardWithCompletion:` 等；`actionValueForId:`/`setActionValue:forId:`；`cloudScriptsEnabled`/`setCloudScriptsEnabled:`。
  - `xradiant/XRModules.h` / `XRScripts.h` / `XRActionDefaults.h` —— 内嵌字节码（4 个模块 GameTask/AlipayThirdJumpTask/AssistTask/UnsupportedRpcTask + AntOrchard.js.qbc）+ 4.0.0 action 默认值；由 `xradiant/tools/gen_xr_blobs.py` 生成（源：脚本库目录 + Temp/pw/userconfig.json）。
  - `xradiant/XRPort.{h,m}` —— jsBridge 就绪后 2 秒跑 AntOrchard.js（芭芭农场），之后 dispatch timer 每 30 分钟复查；总开关 `xr.enableCloudScripts`（默认开）；`XRPortRunNow()` / `XRPortLastRunSummary()` / `XRPortLastRunLogTail()` 暴露给设置页。
  - `xradiant/XRConfigPanel.{h,m}` —— 设置面板新入口「XRadiant 云端脚本（芭芭农场）」（PortEntry.m 的 AntForestSettingsPanel 末尾）：云端脚本总开关 / 立即运行 / 上次运行状态 / 施肥次数(50002) / 余额宝种树(50004) / 金豆夺宝(50013) / 肥料兑换金豆(50014) / 合种组队(50017) / 自动换种(50019)。用户改值存 NSUserDefaults `xr.actionOverrides`。
  - `xradiant/XRCloudClient.{h,m}` + `XRCloudCrypto.{h,c}` + `xradiant/crypto/` —— **云端协议客户端**（v0.3.0）：`/app/user/check` → X-Wing（ML-KEM-768+X25519）握手 → HKDF 三把钥匙（sign/enc/script v3）→ `/app/session/keyExchange`；v2 签名 POST（`XRADIANT-REQUEST-V2`，X-Session-Id/X-Timestamp/X-Nonce/X-Body-SHA256/X-Sig）；AES-256-GCM 信封 + XChaCha20-Poly1305 脚本包双层解密；`GET /app/task/list` 列 44 个脚本 → 批量 `/app/v2/task/script/payload` 下载到 `<Documents>/xradiant-scripts/*.qbc` + `_manifest.json`（含 revision，跳过未变的）；`/app/user/refresh` 轮换 token 并写 NSUserDefaults（xr.cloud.token / refreshToken）。内置初始凭据在 `XRCloudBootstrap.h`（账号 erinhall00@goxok.com / userId 11860 / deviceId xr20261222dev01），默认服务器 **https://xrnt.080866.xyz/prod-api**（token 是在这台登的）。运行时（XRJSEngine）优先用云端下载版本，没下载才回退内嵌快照。
  - proactive refresh（v0.3.2）：`XRPort` 在 `UIApplicationDidBecomeActiveNotification` 与安装时调 `XRCloudClient proactiveRefreshIfDueWithCompletion:`；距上次轮换 > `xr.cloud.proactiveHours`(默认 12h) 就静默 `/app/user/refresh`，新对写 NSUserDefaults（`xr.cloud.lastRefreshAt` 记录）；in-flight 防重入 + `@synchronized`。**实测 refresh 返回的新 token 可过 `/app/user/check`；旧 token 刷新后仍有效**（refresh 是发新对，不吊销旧的）。
  - `xradiant/XRCloudLogin.{h,m}` + `XRCloudCapAssets.h` —— **登录兜底**（v0.3.1）：隐藏 WKWebView 跑官方 Cap 验证码 widget（cap.min.js 内嵌 base64；无 DecompressionStream 的旧 iOS 用 pako data-URL）→ capToken → `POST /app/user/loginNew`（内置账号 + RSA 密码密文 `XR_CLOUD_BOOT_PASSWORD_ENC`，**实测 loginNew 不要邮箱验证码**）→ 新 token/refreshToken 落盘。refreshToken 失效时自动触发（sync 握手失败会先 relogin 再重试）；设置页也有「重新登录（cap 验证）」按钮。
  - `xradiant/crypto/` —— 密码学实现：PQClean ML-KEM-768（clean）+ fips202（含 compat.h）、curve25519-donna（X25519），自写 SHA-256/HMAC/HKDF、AES-256-GCM、XChaCha20-Poly1305、randombytes。全部与参考向量对拍过（含真服务器 payload 端到端回放）。
  - `tests/qjs_host/win_host.c` —— Windows 测试宿主（MinGW gcc + third_party/quickjs 编 quickjs.o 后链接 XRQjsHost.c，喂真 AntOrchard.js.qbc + mock rpc）；`tests/check_xr_runtime.sh` 结构性检查（已挂进 `make test`）。
- **坑**：
  - QuickJS 要 `-DCONFIG_BIGNUM -DCONFIG_VERSION='"2024-02-14"' -D_GNU_SOURCE`，源码来自作者 fork 498953584/quickjs（BC_VERSION 0x43）。
  - 模块加载：`JS_SetModuleLoaderFunc(rt, NULL, loader, opq)`；loader 里 `JS_ReadObject(JS_READ_OBJ_BYTECODE|JS_READ_OBJ_REFERENCE)` → 断言 `JS_VALUE_GET_TAG==JS_TAG_MODULE(-3)` → 返回 `JS_VALUE_GET_PTR(v)`。不设 normalize 时默认归一化对不带点的名字原样保留。模块自己把导出挂 `globalThis["<name>.js"]`，safeImport 取它。
  - requestString strict 语义：requestString/requestStringNew 要求响应 `success===true`（bool true 或字符串 "true"），否则返回 null；requestStringAll/AllNew/AllList 不做 success 过滤。字符串 data 包 `[{}]`（New 家族不包）；对象 data 走 JSON.stringify 不包。
  - 整个运行时是同步阻塞的（sleep=usleep；rpc=信号量等 H5 回包），引擎跑在自己的串行队列；`JS_ExecutePendingJob` 循环泵干。无 host timer，`sleep` 直接阻塞即可（await 非 Promise 立即通过）。
  - XR 脚本 requestString 的 data 参数是**不带大括号的 JSON 片段**（如 `"cooperationId":"X"`），要包成 `[{...}]`；requestStringNew/AllNew 不包。
  - 响应经 PortEntry 的 `portTransformResponseData` 进入，我们在函数第一行喂 `XRPortHandleResponse`，按 `xr_rpc_` 前缀的 callbackId 匹配。
  - baseHook 配置默认值 = 内嵌 4.0.0 action defaultValue；本地改：**50002 施肥次数默认 200**（服务端表里是 "0"，会让农场脚本 `b=0` 直接跳过施肥/任务段）。
  - `Mtop.__requestStructured` 走 h5api.m.taobao.com：sign=md5(token&t&appKey&data)，appKey 12574478，cookie `_m_h5_tk` 首次为空 → 服务端回 FAIL_SYS_TOKEN_EMPTY+Set-Cookie → 重试一次。
  - 桩（返回 null/false，脚本都容错）：Debug.getAuthCode（需 Alipay 内部鉴权）、CryptoUtil 全系、BaseTaskRpcCall 除 getUniqueId 外的 14 个方法、HttpSettings（XR 服务器无登录）、VerifyIdentity.verify=true、Bridge.getSecurityBodyWua="" 等。→ 部分游戏任务/小游戏任务做不了，其余不受影响。
  - 本机没有 Xcode，dylib 只能在 CI 上编译；Windows 可用 `/c/msys64/mingw64/bin/gcc` 编 tests/qjs_host 测 C 运行时（注意脚本路径不能带中文，先 cp 到 ASCII 路径）。
  - 本机 git 推 GitHub 偶发连不上 → 重试即可；curl 带中文 JSON body 要用 python 写 UTF-8 文件再 `--data-binary @file`（GBK console 会坏）。
  - GitHub token 在 Git Credential Manager（`printf "protocol=https\nhost=github.com\n\n" | git credential fill` 取，勿打印）。
- **进度**：
  - [x] 2026-12-22 v0.1.0 CI 构建通过 + Release 上传；自测脚本 CooperatePlantList.js 已内嵌
  - [x] 2026-12-22 v0.2.0 完整云端脚本运行时：XRQjsHost 全 API + 模块加载器 + AntOrchard.js 内嵌 + 设置页 XRConfigPanel + 定时触发；CI 编译通过；Windows 测试宿主验证模块加载 + AntOrchard 全流程（orchardIndex → 协议段 → 施肥等 rpc）
  - [ ] 真机验证 v0.2.0（等用户）：进森林首页看 NSLog `[XRPort] AntOrchard`；设置 →「XRadiant 云端脚本」看 上次运行
  - [x] 2026-12-22 v0.3.0 云端协议客户端进 dylib：X-Wing 握手 / 签名 / 双层解密 / refresh token / 44 脚本批量下载到本地缓存；设置页「从云端更新脚本」；CI 编译通过 + Release
  - [x] 2026-12-22 v0.3.1 云端登录兜底（cap via WKWebView → loginNew）CI 通过 + Release
  - [x] 2026-12-22 v0.3.2 proactive refresh（前台/安装时按 12h 自动轮换 refreshToken）CI 通过 + Release
  - [ ] 真机验证 v0.3.1：设置页「重新登录（cap 验证）」是否成功（隐藏 WebView 跑 cap widget；iOS<16.4 靠 pako 兜底）
  - [ ] 真机验证 v0.3.0：设置 →「XRadiant 云端脚本」→「从云端更新脚本」看是否成功（Console 过滤 `[XRCloud]`）
  - [ ] 其余 43 个脚本未内嵌（可在云端更新后下载；运行时目前只用 AntOrchard + 4 模块）
  - [ ] 补齐 BaseTaskRpcCall 13 方法 / Debug.getAuthCode / CryptoUtil / HttpSettings


## 云端协议要点（v0.3.0，排错用）

- 服务器基址默认 `https://xrnt.080866.xyz/prod-api`（token 在 xrnt 登的；另 5 个镜像在 userconfig serverUrls）。
- 凭据：`XRCloudBootstrap.h` 里是 2026-12-22 在 PC 上 loginNew（cap 验证码用 Edge 无头 + cap-widget 解）拿的一对 token/refreshToken；dylib 每次 call 401 或 30 天没用就 `/app/user/refresh` 一次（**refreshToken 用一次就轮换**，新 pair 写 NSUserDefaults `xr.cloud.token/refreshToken`）。重置凭据 = `[XRCloudClient resetCredentials]`（回到内置对）。⚠ 同一个 refreshToken 若在别处再被用（比如 PC 又跑了一次 refresh），dylib 里存的就废了 → 需重新内置一对。
- 会话：`/app/user/check` 返回 idleTtlMs=3,000,000（闲置 50 分钟）/ absoluteExpiresAt（+4h）；过期就再 check 一次即可（客户端 ensureSession 自动做：45 分钟或临近绝对过期就重握）。
- `GET /app/task/list`（Bearer 即可）返回 49 条 metadata，其中 44 个带 `.js` + scriptRevision（35 script/4 Foundationscript/4 module/1 userscript）。
- v2 请求签名：`X-Sig = b64(HMAC-SHA256(signKey, join("
", ["XRADIANT-REQUEST-V2", "POST", path, "", b64(sha256(bodyBytes)), ts_ms, b64(16B nonce), sessionId])))`。
- 信封 AAD：`join("
", ["XRADIANT-RESPONSE-V2", sessionId, 请求nonce, responseNonce, str(responseTimestamp), path, bodyHash])`；脚本包 AAD：`"XRADIANT-SCRIPT-AAD-V1" + 0x00 + u16be-len 字段(schemaVersion/sessionId/hostId/taskId/taskRevision/bytecodeFormatId)`。
- ciphertext 字段 = 密文 ‖ 16 字节 tag（PyNaCl/cryptography 的合体格式）——我们 C 里要自己拆最后 16 字节。
- 本地缓存目录：`<Documents>/xradiant-scripts/<name>.qbc` + `_manifest.json`（revision/size/time）。XRJSEngine 的 `buildModuleBlobs:` 与 `runAntOrchardWithCompletion:` 都优先读它。


### v0.3.1 登录链细节（2026-12-22）
- **cap 验证**是 cap.js 开源 PoW：`POST /cap/challenge` → `{challenge:{c,s,d}, token, expires, instrumentation}`；80 个挑战 salt=`g(token+k, s)`（FNV-1a→xorshift32 生成 hex），target=`g(token+k+"d", d)`，找 nonce 使 `sha256(salt+dec(nonce))` 前 `4*len(target)` bit 匹配 target。**但 redeem 还要 `instr`（instrumentation 反自动化校验）**——纯算力解会被 403 missing_instrumentation_response，所以必须跑浏览器 widget（WKWebView）。
- `loginNew` body：`{username: 邮箱, password: RSA(PKCS1) 密码密文(固定常量，内嵌), capToken, clientType:"android", deviceId}` → `{userId, token, refreshToken}`；**不需要 emailCode**。
- loginNew 会顶掉旧 token（旧 token 立刻 401）→ 重新登录后必须用新对。
- `XRCloudBootstrap.h` 里 token/refresh 是最新 loginNew 拿的对；密码密文是 Xr123456 的 PKCS1 密文。


### cap 验证 403 实测（2026-12-22，想绕之前先看这条）

- 服务端对 `instr` 是强校验：缺 instr → 403 missing_instrumentation_response；`instr_timeout:true` → 429；`instr_blocked:true` → 403 instr_failed；`instr_error` → 403；伪造 instr（正确 nonce + 假 state/d）→ 403 **failed_challenge**；loginNew 缺/假 capToken → `511 验证码错误`；challenge 一次性（第二次 "Challenge already redeemed"）。
- ⇒ 想拿 capToken 只能让真浏览器跑官方 widget（= v0.3.1 的隐藏 WKWebView 方案）。纯算力解 PoW 只差这层 instr。
- `loginNew` 不要 emailCode；refresh 不吊销旧 token（发新对）；同一 refreshToken 只能刷一次（用过即废，所以别在别处复用）。


### v0.3.3 修复：云端握手 SIG_INVALID（2026-12-22）
- 真机报 `keyExchange 失败：SIG_INVALID`。根因：`xr_hkdf_sha256_32` 的 `info||0x01` 用固定 512 字节栈缓冲，**info 超 511 字节被截断** —— X-Wing binding = label(22)+kemPk(1216)+kemCt(1120)=2358 字节 → sign/enc/script 三把钥匙全错。
- 修复：info 超长改堆缓冲。RFC 向量 info 只有 10 字节，所以当初单测没抓到；**教训：HKDF/TLS 这类 info 要拿真实长度测**。
- 实测（真服务器）：C 派生 keyExchange 200 (v4) → C 派生 signKey 发签名请求 200 → C 派生 enc/script key 解 AntOrchard 48878B sha256 一致。
- 顺带情报：xrn/xrnt 镜像偶发空回包/IncompleteRead，xr.akk.dpdns.org 正常。
