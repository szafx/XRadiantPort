# XRadiantPort (iOS)

在 [AntForestTrollFools](https://github.com/walt-chenp/AntForestTrollFools)（MIT，walt-chenp）的 H5 rpc 桥基础上加装 **QuickJS 字节码运行时**，
用来执行 XRadiant 云端下发的 QuickJS 字节码脚本（BC_VERSION 0x43，QuickJS fork 2024-02-14）。

## 目录
- `third_party/quickjs/` —— QuickJS 2024-02-14 fork 源码（BC_VERSION 0x43 与 XRadiant 字节码一致）
- `xradiant/XRJSEngine.{h,m}` —— QuickJS 运行时 + XR 4.0.0 JS 全局 API（requestString 家族 / Log / 各类桩）
- `xradiant/XRH5Bridge.{h,m}` —— requestString 的实现：往支付宝 H5 页（森林首页）灌 `{"handlerName":"rpc",...}` 消息，等回调
- `xradiant/XRPort.{h,m}` —— 接线：在 PortEntry 的 transformResponseData hook 里喂响应；绑定 jsBridge 后自动跑一次自测
- `xradiant/XRTestScript.h` —— 内嵌的测试脚本 CooperatePlantList.js.qbc（603B）

## 构建
GitHub Actions：push 到 main 触发 `.github/workflows/build.yml`（runner: macos-15-intel）。
产物：`build/XRadiantPort-v0.1.0.dylib`（arm64+arm64e，iOS15+）、`...-iOS14.dylib`。
本地构建：`make all`（需 Xcode）。

## v0.1.0 自测
在 TrollFools 里把 `XRadiantPort-v0.1.0.dylib` 注入支付宝 → 打开 **蚂蚁森林首页** →
约 2 秒后弹窗「XRadiantPort 自测」：
- `OK ... 合种列表同步[N条]`：N>0 说明 requestString→H5 rpc→回包 全链路通了
- `FAIL: ...`：是 JS 异常（会带 stack）

## 已知限制（v0.1.0 仅自测）
- 仅实现 requestString 家族的 H5 rpc；Http / Mtop / HttpSettings / BaseTaskRpcCall 等是桩
- TaskRecord / Extensions / Statistics / RuntimeInfo 都是内存桩（不持久化）
- 模块导入(safeImport) 尚未实现模块加载器
- 只有 4 个脚本用到的 Http / 13 处 Mtop 未实现
