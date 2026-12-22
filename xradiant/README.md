# XRadiantPort (iOS) — `xradiant/` 模块

在 [AntForestTrollFools](https://github.com/walt-chenp/AntForestTrollFools)（MIT）的 H5 rpc 桥基础上，
加装 **QuickJS 字节码运行时**，用来执行 XRadiant 云端下发的 QuickJS 字节码脚本（BC_VERSION 0x43，QuickJS fork 2024-02-14）。

## 目录

| 文件 | 作用 |
|---|---|
| `XRQjsHost.{h,c}` | 纯 C 运行时宿主：完整 XRadiant 4.0.0 JS API 面 + 模块加载器 + JS prelude（safeImport/safeRun、Mtop polyfill） |
| `XRJSEngine.{h,m}` | ObjC 宿主回调（H5 rpc / mtop / HTTP / 配置 / KV / 日志）与运行入口 |
| `XRPort.{h,m}` | 接线：喂回包、jsBridge 就绪后 2 秒跑 AntOrchard.js、每 30 分钟复查 |
| `XRConfigPanel.{h,m}` | 设置页「XRadiant 云端脚本（芭芭农场）」 |
| `XRModules.h` / `XRScripts.h` / `XRActionDefaults.h` | 自动生成的嵌入字节码与 action 默认值 |
| `XRCloudClient.{h,m}` | XR 云端协议客户端（X-Wing 握手、签名请求、双层解密、token refresh、脚本批量下载缓存） |
| `XRCloudCrypto.{h,c}` + `crypto/` | 自带密码学（ML-KEM-768 / X25519 / SHA-256 / SHA3 / AES-256-GCM / XChaCha20-Poly1305） |
| `XRCloudBootstrap.h` | 内置初始 token/refreshToken（自动轮换并持久化） |
| `tools/gen_xr_blobs.py` | 生成上面三个头文件的脚本 |
| `../tests/qjs_host/win_host.c` | Windows（MinGW gcc）测试宿主 |

## 已实现的 JS API（XRadiant 4.0.0）

- requestString / requestStringNew / requestStringAll / requestStringAllNew / requestStringAllList
- Log（other/error/farm/forest/debug/record/i/printStackTrace）
- BaseHook + baseHook（getBoolean/getInt/getString/getFloat/getList/getMap/saveValue/getUserAction/getFriendName；userId/userName/isRealName/isUserLarge）；Action 常量
- TaskRecord（save/hasToday/getToday/getTodays/hasWeek/hasMonth/hasEvery3Hours/hasEvery12Hours/hasIntervalHours/hasTodayCount/getLast/getLastExpand/has；NSUserDefaults 持久化）
- Extensions / RuntimeInfo / Statistics / TeamOperationCache / OtherUser
- Http（get/post/postForm/exchange/getBytesBase64；NSURLSession 同步）
- HttpSettings（常量与空实现：无 XR 服务器登录）
- Mtop（`__requestStructured` → h5api.m.taobao.com）＋ 官方 Mtop polyfill（get/post/requestCap/requestData）
- SystemTimer.addTask（到点 JS 源落 kv）、DateUtil（formatDate/formatBetween）、UrlUtils.getUrlParam、RandomUtil、Base64、md5Encode、uuid、sleep、getServerTime
- NotificationUtil.notify、VerifyIdentity、Bridge、Debug、CryptoUtil、BaseTaskRpcCall（getUniqueId 真实，其余桩）

## 已知限制

- `Debug.getAuthCode` / `CryptoUtil` / `BaseTaskRpcCall`（除 getUniqueId）/ `HttpSettings` 为桩 → 依赖 Alipay 内部鉴权/XR 服务器的任务做不了
- 只内嵌了 AntOrchard.js（芭芭农场）+ 4 个模块；其余脚本要再加
- Mtop 用 h5api 签名（与 upstream mtop 相同方案），部分 mtop 接口可能需要其它签名（未全量验证）

## 构建

GitHub Actions：push main 触发 `.github/workflows/build.yml`（runner: macos-15-intel）。
产物：`build/XRadiantPort-v0.2.0.dylib`（arm64+arm64e，iOS15+）、`...-iOS14.dylib`。

## 测试（Windows 可行）

```bash
# 先编 quickjs 对象文件（只需一次）
gcc -O1 -w -D_GNU_SOURCE -DCONFIG_BIGNUM -DCONFIG_VERSION='"2024-02-14"' -c third_party/quickjs/quickjs.c -o quickjs.o  # 还有 libregexp/libunicode/cutils/libbf
# 编 win_host + XRQjsHost.c，喂脚本事例
win_host.exe scripts/AntOrchard.js.qbc scripts
```
