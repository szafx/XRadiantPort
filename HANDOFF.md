# XRadiant 云端脚本库 + iOS 运行时（XRadiantPort）· 交接文档（2026-12-22）

## 一句话现状

XRadiant 4.0.0 的云端脚本库已**全部还原**（44 个脚本：下载→两层解密→QuickJS 反汇编，存 `XRadiant脚本库_4.0.0/`）；
iOS 端在 AntForestPort 的 H5 rpc 桥上加了 QuickJS 字节码运行时，**v0.1.0 已在 GitHub Actions 编译通过并发布**
（`szafx/XRadiantPort`），等真机上 TrollFools 注入后跑自测脚本 `CooperatePlantList.js` 验证。

---

## 一、交付物在哪

| 东西 | 位置 |
|---|---|
| 脚本库（44 个 .qbc + .dis.txt + .meta.json + README） | `C:\Users\panyaohui\Desktop\研发\加密与逆向\XRadiant脚本库_4.0.0\` |
| iOS 工程（fork of AntForestTrollFools） | `C:\Users\panyaohui\Desktop\研发\加密与逆向\XRadiantPort\` = https://github.com/szafx/XRadiantPort |
| iOS dylib（本机已有） | `...\XRadiantPort\dist\XRadiantPort-v0.1.0.dylib`（iOS15+）与 `...-iOS14.dylib`（iOS14）|
| GitHub Release | https://github.com/szafx/XRadiantPort/releases/tag/v0.1.0 |
| XRadiant 4.0.0 APK 原件 | `D:\Documents(import)\xwechat_files\pyr5211314_9991\msg\file\2026-12\XRadiant_4.0.0.apk.1` |
| 临时工作区（脚本、账号 token、调用脚本） | `C:\Users\panyaohui\AppData\Local\Temp\pw\`（login.json / xr_full.py / xr_all.py 等）|
| WSL 反编译产物 | `~/xr`（3.5.2）、`~/xr4`（4.0.0，含 `DecodeStr.java` 字符串解密器）|

> 另：`~/.claude/solutions.md` 已追加 2026-12-22「XRadiant 4.0.0 云端脚本协议还原」条目。

## 二、背景 / 已完成（时间线）

1. **定位**：用户要 XRadiant（支付宝 LSPosed 模块）**云端下发的 JS 脚本库**（用于 iOS）。先确认了 XRadiant 3.5.2 的 API/JS API 面（np3/kp3/lq/h24）。
2. **注册/登录**：`/app/user/register` 要求 email+emailCode+**RSA 加密后的 password**（用 APK 里内置公钥 RSA/ECB/PKCS1 加密、base64 无换行）；登录 `loginNew` 的 username 填**邮箱**。Cap 人机验证用本机 Edge 无头浏览器跑官方 cap-widget 解（Temp/pw + playwright-core，拿 capToken）。账号已建：`erinhall00@goxok.com` / 密码 `Xr123456`，userId **11860**。
3. **拿到 4.0.0 APK（用户提供）** → jadx 反编译（WSL）→ 还原 v4 握手与 v2 接口签名（见第三节）。
4. **批量下载解密 44 个脚本**：35 任务脚本 + 5 Foundationscript + 4 module（GameTask.js 等），用 TimouL/xr-script-capture 的 `qbc_dis.py` 反汇编（tools 存 `XRadiant脚本库_4.0.0/tools/`）。
5. **iOS 端**（本轮）：fork AntForestPort → `szafx/XRadiantPort`，加 `third_party/quickjs`（作者 fork，BC_VERSION 0x43）+ `xradiant/` 运行时 → Actions（macos-15-intel）构建成功 → v0.1.0 Release。

## 三、协议要点（写代码/排错用）

服务端：`https://xrn.080866.xyz/prod-api/`（还有 xrnt / xr.akk.dpdns.org / cfxr… 共 6 个，`app/user/config.serverUrls` 可查；旧门户 xra/xradiant 已死）。
API 文档公开：`/prod-api/v3/api-docs`（386 个接口）。

**会话握手（sessionCryptoVersion=v4，X-Wing）**
- `POST /app/user/check`（Bearer）→ `sessionId / serverNonce(16B b64) / serverKemPublicKey(1216B=X-Wing pk=ML-KEM-768 ek 1184 ‖ X25519 pk 32) / serverEcdhPublicKey / serverSignatureV3/V4 / idleTtlMs / handshakeTtlMs(60s) / absoluteExpiresAt`
- 客户端 X-Wing 封装（ct=1120=mlkem_ct 1088‖x25519 ct 32），`ss=SHA3-256(ss_mlkem‖ss_x25519‖ct_x25519‖pk_x25519‖label{5c 2e 2f 2f 5e 5c})`（作者 quickjs-wrapper 的 libsodium fork kem_xwing.c）
- `salt=clientNonce(16)‖serverNonce(16)`；`info = label‖kemPk‖kemCt`；HKDF-SHA256 → 三把钥匙：
  **`XRadiant app enc v3`** / **`XRadiant app sign v3`** / **`XRadiant app script v1`**
- `mac = b64(HMAC-SHA256(signKey, "\n".join(["XRADIANT-KEY-EXCHANGE-V3", sessionId, ts(ms), clientNonceB64, serverNonceB64, userId("11860"), "v4", "X-Wing", "xwing-hkdf-sha256-v1", b64(sha256(kemPk)), b64(sha256(kemCt))])))`
- `POST /app/session/keyExchange` `{sessionId, clientNonce, timestamp, sessionCryptoVersion:"v4", keyAgreement:"X-Wing", clientEcdhPublicKey:"", kemCiphertext:b64(ct), mac}` → 200，返回 acceptedCryptoVersion v4

**v2 接口签名头（否则 SESSION_INVALID）**（`/app/v2/task/list`、`/app/v2/task/script/payload`、`/app/device/register-token`…）
- `Authorization: Bearer <JWT>` + `X-Session-Id` + `X-Timestamp`(ms) + `X-Nonce`(16B b64) + `X-Body-SHA256`(b64(sha256(原始body))) + `X-Sig`
- `X-Sig = b64(HMAC-SHA256(signKey, "\n".join(["XRADIANT-REQUEST-V2", METHOD大写, "/"+path, "", bodyHashB64, ts, nonceB64, sessionId])))`（path 如 `/app/v2/task/script/payload`，不带 query）

**拉脚本**：`POST /app/v2/task/script/payload` `{taskId, taskRevision(=scriptRevision), hostId:"ALIPAY"}`
→ 响应 `{iv(12B b64), ciphertext, responseNonce, responseTimestamp, idleExpiresAt}`
- 第1层 AES-256-GCM：key=**encKey**，iv，AAD=`"\n".join(["XRADIANT-RESPONSE-V2", sessionId, 请求nonce, responseNonce, str(responseTimestamp), 请求path, 请求bodyHash])`
- 解开是 JSON `xm4`：`{schemaVersion, sessionId, hostId, taskId, taskRevision, bytecodeFormatId:"qjsc-2024-02-14", iv(24B b64), ciphertext}`
- 第2层 **XChaCha20-Poly1305**：key=**scriptKey**，nonce=iv(24B)，AAD=`"XRADIANT-SCRIPT-AAD-V1" + 0x00 + u16be(len)字段…` 顺序：schemaVersion(十进制字符串), sessionId, hostId, taskId, taskRevision, bytecodeFormatId（每字段 u16be 长度 + utf8）
- 明文 = **QuickJS 字节码**（BC_VERSION 0x43），不是 JS 源码。

**任务清单**：`GET /app/task/list`（只给元数据，无脚本）；`GET /app/user/config`（tasks/extensions/menus/actions…）；v2 列表 `POST /app/v2/task/list` `{"type":"module"}` 或 `{"type":"script"}`（响应同样是两层加密信封）。

**脚本里的 JS API 面（4.0.0，来自 c34/f34/h34 解码）**：
`requestString / requestStringNew / requestStringAll / requestStringAllNew / requestStringAllList`（→ 支付宝 mRPC，**不是 HTTP**）、`requestRpc / getPreFetchData`、
`Log{other,error,farm,forest,debug,record,i,printStackTrace}`、`UrlUtils.getUrlParam`、`HttpSettings{postJson,postSignedJson,put,putSignedJson,getHttp,TASK_RECORD_PUSH…}`、`TeamOperationCache`、
`Http{postForm,post,get,exchange,getBytesBase64,postMultipartBase64}`、`RandomUtil`、`Base64{encodeToString,decode,concat}`、`SystemTimer.addTask`、`DateUtil`、
`BaseHook`/`baseHook{getBoolean,getInt,getString,getFloat,getList,getMap,getFriendName,getUserAction,saveValue,showAction,userId,userName}`、
`Action{YD=7000,MYSL=0,QT=100,QT_HY=1010,ZMXY=6000,CONSUME_GOLD=210000,MYZY=2000,SQWZ=13000,HB=6600,MEMBER=24000,NC=50000,FAMILY=220000,HY=10000,HZ=12000,WSYH=9000,SP=23000,MYXC=4000}`、
`BaseTaskRpcCall{getUniqueId,handleType,programInvoke,getAnswer,assistFriend,xlightPlugin,answerQuestion,getCollectRpcEntity,handleErr,queryHomePage,signInTrigger,doTask,trigger,gameTask,gameTaskNew}`、
`NotificationUtil.notify`、`Statistics`、`TaskRecord{save,hasToday,getToday,getTodays,hasMonth,hasWeek,hasEvery12Hours,hasEvery3Hours,hasIntervalHours,hasTodayCount,getLast,getLastExpand,has}`、
`Extensions{save,getList,getTaskList,getByName,getByNames}`、`RuntimeInfo`、`Friend`、`Debug`、`Bridge`、`Mtop{request,__requestStructured}`、`VerifyIdentity`、`CryptoUtil`、`OtherUser`、`__xradiantAiChatNative.invoke`、
`getServerTime / getStackTrace / startPage / hook / lastLocationInfo / hostVersionName / expand / state / displayName / tag / executeIntervalInt`；
bootstrap 里注入 `safeImport / safeRun`（`new Function("p","return import(p)")`）。

> 脚本里 `requestString(op, data, sleepMs?, tag?, extra?)` 的 data 是**不带大括号的 JSON 片段**（如 `"cooperationId":"X"`），Android 端包成 `[{...}]` 再发；`requestStringNew/AllNew` 不包。

## 四、iOS 工程结构（XRadiantPort）

- fork 自 walt-chenp/AntForestTrollFools（MIT）v3.3.2；上游功能全保留（悬浮叶子/面板/森林庄园农场自动化…）
- 新增：`third_party/quickjs/`（QuickJS 2024-02-14 fork，`BC_VERSION 0x43`）；`xradiant/XRJSEngine.{h,m}`（运行时+全局API）、`XRH5Bridge.{h,m}`（requestString→H5 rpc）、`XRPort.{h,m}`（接线+自测弹窗）、`XRTestScript.h`（内嵌 CooperatePlantList.js.qbc）
- 接入点（PortEntry.m 改 3 处）：`#import "xradiant/XRPort.h"`；constructor 里 `initializeManager();` 后 `XRPortInstallIfNeeded();`；`portTransformResponseData` 第一行 `XRPortHandleResponse(value);`
- 机制：`requestString` → `XRH5Bridge.callRPC`（`[{"handlerName":"rpc","data":{"operationType","requestData","getResponse":true},"callbackId":"xr_rpc_…"}]` → `[manager safeFlushBridge:bridge message:url:]`）→ 同步等信号量 → 响应从 `portTransformResponseData` 经 `XRPortHandleResponse` 按 `xr_rpc_` 前缀回填。
- 构建：`make all`（需要 Xcode / xcrun、iOS SDK）；QuickJS 四个 arch 归档先编（`-D_GNU_SOURCE -DCONFIG_BIGNUM -DCONFIG_VERSION='"2024-02-14"'`）再链 dylib。
- CI：`.github/workflows/build.yml`，push main 触发，runner **`macos-15-intel`**（⚠ macos-14/13 已退役会秒 cancelled，macos-15 是 arm64）。产物 artifact `XRadiantPort-dylib`。
- **v0.1.0 已实现**：QuickJS 运行、requestString 家族（5 个）→ H5 rpc、Log、Action、BaseHook 桩、RandomUtil/Base64/DateUtil/SystemTimer、Extensions(内存)/TaskRecord 等桩、displayName/tag；自测：jsBridge 绑定后 2s 自动跑 CooperatePlantList.js 并 UIAlert 弹结果（Console 过滤 `[XRPort]` 看日志）。
- **未实现/待办**：模块加载器（safeImport/JS_ResolveModule：4 个 module qbc 已下载，需注册 JS module loader）；BaseTaskRpcCall 的 13 个方法（多要走特定 op / XR 云端 AI 答题）；Http（17 处，NSURLSession 容易）；Mtop（13 处，需找 H5 mtop 通道或暂不支持）；HttpSettings（对 XR 自己云端，可改指我们的 server 或桩）；TaskRecord/Statistics 持久化（现在是内存桩 → hasToday 恒 false）；`hook` 等杂项；各脚本用到的其余深桩。

## 五、下一步（按顺序）

1. **真机验证 v0.1.0**：TrollFools 注 `XRadiantPort-v0.1.0.dylib` 注入支付宝（先移除 AntForestPort dylib，本包已含其全部功能）→ 杀进程重开 → 进蚂蚁森林首页 → 2 秒后弹「XRadiantPort 自测」：
   - `OK … 合种列表同步[N条]` N>0 → 链路通（requestString→H5 rpc→回包→QuickJS）
   - `[0条]` → 脚本跑了但 RPC 没数据（看该 op 是否被森林页 rpc 通道拒/参数错）
   - `FAIL` → 把错误栈 / Console `[XRPort]` 日志发来
2. 通了之后：实现模块加载器（4 个 module）；按脚本使用频次补 API（Log 736 / TaskRecord 200 / safeImport 60 / BaseTaskRpcCall 58 / BaseHook 40 …；**没有脚本用 JavaBridge**）；挑小脚本（ProtectOcean.js 834B / CooperatePlantList.js 603B → EnergyRain.js 3.5KB …）逐个跑。
3. 若要「真正的云端下发」：把 `xr_full.py` 的握手/签名/解密协议搬进 dylib（或内置脚本快照）；JWT 约 24h 过期，重登需新的邮箱验证码（`/sendCode/{email}` → erinhall00@goxok.com），或干脆不走作者服务器。

## 六、关键的坑 / 经验

- **pw0.y 字符串解密**（4.0.0）：jadx 反出来的 `<< 32` 在 int 上等于不位移（32&31=0）、`jf2.x` 也有 int 溢出——别信 jadx 文本，按字节码写（WSL `~/xr4/DecodeStr.java`，`java DecodeStr <long...>`）。
- **CI runner**：macos-14/13 退役（秒 cancelled，check-run annotation 才说原因）；用 `macos-15-intel`。
- **本机 git push GitHub 偶发连不上/被 reset** → 循环重试即可。
- **curl 传含中文的 JSON body** 在 Git Bash 会被 GBK 搞坏 → python 写 UTF-8 文件 + `--data-binary @file`。
- **TSD**：python 写的 `.py` 会被加密（`.txt/.md/...` 明文）；从 GitHub 下的 `.py`（qbc_dis.py 等）会被盖密文 → 存成 `.txt` 用 `python x.txt` 跑。写 `.md` 仍走 python open().write + 验头。
- **qbc_dis.py 在 Windows 要 `PYTHONUTF8=1`**（否则 open 写 GBK 报 UnicodeEncodeError）；需要 `quickjs-opcode.h`/`quickjs-atom.h` 在同目录（.txt 复制回 .h 即可）。
- **WSL 调用**：`wsl.exe -d Ubuntu -- bash -c '...'` 里 `$()`/变量易被外层吞 → 复杂操作写成脚本到 `/mnt/c/...` 再 `bash /mnt/c/...`；WSL 用户名 `pyh919597378`；`~/xr` = jadx jars（maven aliyun 拉的）、`~/xr/out`（3.5.2 反编译）、`~/xr4/out`（4.0.0）。
- **GitHub 凭据**：无 gh CLI；token 在 Git Credential Manager：`printf "protocol=https\nhost=github.com\n\n" | git credential fill`（szafx，scope gist/read:org/repo/workflow）。
- **XRadiant 官方源**：GitHub 只到 3.5.2 APK；4.0.0 从用户微信文件拿到。作者 `498953584`（LeoXiong），公开 repo `quickjs-wrapper` 有密封握手 C++ 源码（X-Wing + HKDF labels）、`quickjs` fork 是 BC_VERSION 0x43 那份。

## 七、验证脚本（Python，Temp/pw/）

- `xr_handshake4.py` — v4 握手（do_session: check + keyExchange）
- `xr_full.py` — 握手 + 签名请求 + 两层解密（signed_call / decrypt_layer2）
- `xr_all.py` / `xr_all2.py` — 批量拉 44 个脚本
- `xr_modlist2.py` — v2 列表解密
- token 在 `login.json`（JWT，约 24h 过期）


---

## 八、2026-12-22 v0.2.0：完整云端脚本运行时（XRQjsHost）

**目标**：把「XRadiant 云端脚本运行时」补完（完整版），让 iOS 端能真正跑云端脚本（首个落地：芭芭农场 AntOrchard.js）。

**新增/重写**（见 `CLAUDE.md` 架构节）：
- `xradiant/XRQjsHost.{h,c}` —— 纯 C 完整运行时宿主（API 全表 + 模块加载器 + 官方 safeImport/safeRun & Mtop prelude）。
- `xradiant/XRJSEngine.{h,m}` —— ObjC 宿主回调（H5 rpc / h5api mtop / NSURLSession HTTP / NSUserDefaults 配置·KV）。
- `xradiant/XRModules.h` / `XRScripts.h` / `XRActionDefaults.h` —— 内嵌 4 模块 qbc + AntOrchard.js.qbc + 4.0.0 action 默认值（生成器 `xradiant/tools/gen_xr_blobs.py`）。
- `xradiant/XRPort.m` —— 去掉自测弹窗，改为：jsBridge 就绪后 2 秒跑 AntOrchard.js（`xr.enableCloudScripts` 默认开），之后每 30 分钟复查。
- `xradiant/XRConfigPanel.{h,m}` + PortEntry.m 设置面板新入口「XRadiant 云端脚本（芭芭农场）」：总开关 / 立即运行 / 上次运行 / 施肥次数 / 余额宝种树 / 金豆夺宝 / 肥料兑换金豆 / 合种组队 / 自动换种。
- `tests/qjs_host/win_host.c`（Windows 测试宿主）+ `tests/check_xr_runtime.sh`（`make test` 已挂）。

**验证**：
- Windows（MinGW gcc 16）编译 XRQjsHost.c 通过；用真 AntOrchard.js.qbc + 4 模块 + mock rpc 跑通：safeImport→动态 import 加载 GameTask.js 等 3 模块、orchardIndex 全流程、ta() 各 rpc、orchardSpreadManure 等，无未处理异常。
- CI（macos-15-intel）编译通过并产出 dylib（v0.2.0）。
- **未做真机验证**（等用户）：进森林首页看 NSLog `[XRPort] AntOrchard …`；设置 →「XRadiant 云端脚本」看运行状态。

**已知限制**：Debug.getAuthCode / CryptoUtil / BaseTaskRpcCall（除 getUniqueId）/ HttpSettings 为桩（无 Alipay 内部鉴权 / 无 XR 服务器登录）；只内嵌 AntOrchard.js。


---

## 九、2026-12-22 v0.3.0：云端协议客户端进 dylib（可在插件内更新脚本）

**做了什么**：用户要求把「拉取云端最新脚本」的逻辑也搬进 dylib：
- `xradiant/crypto/`：vendored PQClean ML-KEM-768 + fips202 + curve25519-donna；自写 SHA-256/HMAC/HKDF、AES-256-GCM、XChaCha20-Poly1305、randombytes（全部与参考向量对拍）。
- `xradiant/XRCloudCrypto.c`（X-Wing 封装 + base64）、`xradiant/XRCloudClient.m`（check/keyExchange 握手、X-Sig 签名请求、双层解密、token refresh、44 脚本批量下载 + 本地缓存）。
- `xradiant/XRCloudBootstrap.h`：内置 2026-12-22 的 token/refreshToken（账号 erinhall00@goxok.com）；`XRCloudClient` 自动 refresh 并持久化。
- `XRJSEngine` 优先用云端下载的 AntOrchard/4 模块；`XRConfigPanel` 新增「从云端更新脚本」按钮 + 状态行。
- 验证：C 端对**真服务器最新 AntOrchard.js payload** 回放两层解密（48878B，sha256 与 Python 一致）；CI 通过；Release v0.3.0 已发。**未真机验证**。


## 十、2026-12-22 v0.3.1：云端重新登录兜底（cap 验证码 via 隐藏 WKWebView）

- `XRCloudLogin.{h,m}`：隐藏 WKWebView + 内嵌 cap.min.js（`XRCloudCapAssets.h`，pako 2.1.0 data-URL 兜底旧 iOS 无 DecompressionStream）→ 官方 Cap widget 解验证码拿 capToken → `loginNew`（username + 内置 RSA 密码密文 + capToken + clientType/deviceId，**无 emailCode**）→ 新 token/refreshToken 写 NSUserDefaults。
- `XRCloudClient`：`reloginWithCompletion:`；`syncScriptsSync` 在 ensureSession 失败时自动 relogin 一次后重试。
- 设置页加「重新登录（cap 验证）」按钮。
- 实测：无头浏览器同款流程通过（含删掉 DecompressionStream 走 pako 也过）；loginNew 200；旧 token 随即 401。
- 产物：Release v0.3.1（dylib 在 dist/ 与 Release）。**未真机验证**。


## 十一、2026-12-22 v0.3.2：refreshToken 主动保活（proactive refresh）

- 用户选「让 refresh 链别闲着」：`XRCloudClient proactiveRefreshIfDueWithCompletion:`，`XRPort` 在 App 回前台（`UIApplicationDidBecomeActiveNotification`）和安装时触发；距上次轮换 >12h（`xr.cloud.proactiveHours` 可调）就调 `/app/user/refresh` 轮换并存盘；失败静默。
- 顺带实测：refresh 返回的新 token 能过 check（200）；旧 token 刷新后仍有效；loginNew 才吊销旧 token。
- cap 403 强校验探测结论见 CLAUDE.md「cap 验证 403 实测」。
- Release v0.3.2（dylib 在 dist/ + Release）；**未真机验证**。


## 十二、2026-12-22 v0.3.3：修 SIG_INVALID（HKDF info 截断）

- 真机 v0.3.1/0.3.2 报 `keyExchange 失败: SIG_INVALID`。
- 根因 `xr_hkdf_sha256_32`：512B 栈缓冲把 2358B 的 X-Wing binding 截成 511B → 三把钥匙全错。
- 已修（短 info 走栈、长 info 走堆），C 端对真服务器完整握手验证通过：keyExchange 200 → 签名 payload 200 → 双层解密 AntOrchard 48878B 一致。
- Release v0.3.3；装 v0.3.3 后再点「从云端更新脚本」应成功。
