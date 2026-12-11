# 发布 VS Code 扩展（AlgoCopy）到 Marketplace

本文记录如何把 `extensions/vscode` 的扩展公开发布到 VS Code Marketplace。面向发布维护者。

## 现状与背景

- 发布者 ID 是 `reed`：Marketplace 上 `reed` 页面存在，而 `algocopy`、`ame-code` 都不存在。`extensions/vscode/package.json` 的 `publisher` 必须是 `reed`。
- 历史问题（0.1.0 / 0.1.1）：扩展条目存在于 Marketplace，但匿名访问返回 **403 AccessDenied**（`Token /reed/algocopy`）、`vsce show` 查不到、VS Code 搜不到，等同于“未公开”。对照已公开扩展 `ms-python.python`，同接口返回 200。
- **根因**：本项目用 `scripts/package-vsix.ps1` 手工拼 vsix，再用 `vsce publish --packagePath` 原样上传。服务器读取 `extension.vsixmanifest` 里的 `<GalleryFlags>` 决定公开状态；缺少 `<GalleryFlags>Public</GalleryFlags>` 时会被当成未公开处理（即便同时 publish 了新版本）。
- **修复**：在 vsixmanifest 的 `<Metadata>` 中写入 `<GalleryFlags>Public</GalleryFlags>` 后发布新版本即公开。0.1.2 起已修复：`vsce show reed.algocopy` 正常，匿名 `latest/vspackage` 返回 200，flags 为 `validated, public`。

## vsixmanifest 必须包含 `GalleryFlags=Public`

- 走 `vsce publish --packagePath` 时，vsce 原样上传指定 vsix，服务器按其中的 `<GalleryFlags>` 设定公开状态；`package-vsix.ps1` 必须写 `<GalleryFlags>Public</GalleryFlags>`，否则扩展会一直“未公开”。
- 若改用 `vsce package` 从扩展目录打包，vsce 会自动写 `Public`，无需手写。

## 一次性配置：Trusted Publishing（推荐，替代 PAT）

Azure DevOps 全局 PAT 已于 2026-12-01 退役，推荐用 GitHub Actions OIDC 发布：

1. 打开 <https://marketplace.visualstudio.com/manage>，登录拥有发布者 `reed` 的 Microsoft 账号。
2. 进入 `reed` -> **Trusted Publishing** -> **Create**，填写：
   - Repository owner：`ame-code`
   - Repository：`AlgoCopy`
   - Workflow：`publish-marketplace.yml`
   - Environment：留空
3. 保存。之后 `.github/workflows/publish-marketplace.yml` 就能用 `vsce publish --oidc` 发布。

## 发布一个新版本（推荐流程）

> 重要：`0.1.0` 在商城已存在，**不能复用**。每次重新发布都要升版本号，例如 `0.1.1`。

1. 升版本（两处必须一致，`scripts/check-version.ps1` 会校验）：
   - 仓库根 `version.txt`
   - `extensions/vscode/package.json` 的 `"version"`
2. 构建 CLI（Windows，MSVC + LLVM）：`scripts\build.bat`
3. 打包 vsix：`pwsh -File scripts\package-vsix.ps1`，生成 `dist\algocopy-<版本>.vsix`（内含 `bin/algocopy.exe`、`bin/clang-resource/`、许可证与归属材料）。
4. 建 GitHub Release：tag 用 `v<版本>`，上传 `dist\algocopy-<版本>.vsix` 与 `dist\algocopy-<版本>-win64.zip`。
5. 发布到 Marketplace：发布 GitHub Release 后会自动触发 `publish-marketplace`，它按平台发布**两个专用包**：
   - `win32-x64`：从 Release 里的 `algocopy-<版本>.vsix` 解出 `extension/`，重新打成 `TargetPlatform=win32-x64`；
   - `linux-x64`：在 CI 上从源码构建原生 CLI，打成 `TargetPlatform=linux-x64`。

   VS Code 客户端会按自己的平台自动选择对应包（Windows→win32-x64，Linux→linux-x64）。
   - 也可手动触发 `publish-marketplace`（`version` 填 `<版本>`，不带 v）重发。
   - 本地/管理页兜底：`npx @vscode/vsce@latest publish --packagePath <某个 .vsix>`，或 manage -> `reed` -> AlgoCopy 上传。

## 验证发布成功

- `npx @vscode/vsce@latest show reed.algocopy` 能看到新版本。
- 匿名下载应恢复 200（当前是 403）：
  `curl -I .../publishers/reed/vsextensions/algocopy/latest/vspackage`
- 浏览器打开 <https://marketplace.visualstudio.com/items?itemName=reed.algocopy> 应正常显示、可安装。

## 备注

- 只想让人能装、不想上架商城也可以：GitHub Release 的 `.vsix` 已是公开可下载，用户用 VS Code 的 **Install from VSIX...** 即可，这不属于"没公开"。
- 若要在管理页确认下架原因，看 AlgoCopy 的 **Availability** 状态与是否收到 Microsoft 的下架通知邮件。

## 平台专用包说明

- 商店按平台下发：发布的是 `win32-x64` 与 `linux-x64` 两个平台包，不再发"通用包"。
- Windows x64 / Linux x64 用户会拿到对应平台包；其它平台（如 macOS、win32-arm64）没有匹配的 target，会回退到更早的通用版本（若有）。
- Linux 用户也可直接从 GitHub Release 下载 `algocopy-<版本>-linux-x64.vsix` 手动安装（见 [`docs/LINUX.md`](LINUX.md)）。
