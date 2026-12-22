# CLAUDE.md — XRadiantPort (iOS)

- **目标**：在 AntForestTrollFools（H5 rpc 桥）基础上，给 iOS 支付宝加上 XRadiant 云端 JS 脚本（QuickJS 字节码）运行时。
- **上游**：fork of walt-chenp/AntForestTrollFools（MIT）。本仓库 main = 上游 v3.3.2 + `xradiant/` 模块。
- **数据源/协议**：脚本来自 XRadiant 4.0.0 云端（协议还原见 `研发/加密与逆向/XRadiant脚本库_4.0.0/README.md`）；本仓库不连服务器，脚本内嵌/由调用方喂入。
- **交付物**：GitHub Release `v0.1.0`（https://github.com/szafx/XRadiantPort/releases）里两个 dylib（iOS15+/iOS14，arm64+arm64e）。
- **构建管线**：push main → GitHub Actions `.github/workflows/build.yml`（runner **macos-15-intel**；macos-14 已退役、macos-13 已退役、macos-15 是 arm64）→ `make all` → artifact `XRadiantPort-dylib` + Release 手动上传。
- **坑**：
  - QuickJS 要 `-DCONFIG_BIGNUM -DCONFIG_VERSION='"2024-02-14"' -D_GNU_SOURCE`，源码来自作者 fork 498953584/quickjs（BC_VERSION 0x43）。
  - XR 脚本 requestString 的 data 参数是**不带大括号的 JSON 片段**（如 `"cooperationId":"X"`），要包成 `[{...}]`；requestStringNew/AllNew 不包。
  - 响应经 PortEntry 的 `portTransformResponseData` 进入，我们在函数第一行喂 `XRPortHandleResponse`，按 `xr_rpc_` 前缀的 callbackId 匹配。
  - 本机 git 推 GitHub 偶发连不上 → 重试即可；curl 带中文 JSON body 要用 python 写 UTF-8 文件再 `--data-binary @file`（GBK console 会坏）。
  - GitHub token 在 Git Credential Manager（`git credential fill` 取，勿打印）。
- **进度**：
  - [x] 2026-12-22 v0.1.0 CI 构建通过 + Release 上传；自测脚本 CooperatePlantList.js 已内嵌，注入支付宝进入蚂蚁森林后弹窗显示结果
  - [ ] 真机验证（等用户）
  - [ ] 模块加载器（safeImport/GameTask.js 等 4 个模块）
  - [ ] 补齐 BaseTaskRpcCall / Http / Mtop / HttpSettings 等全局
