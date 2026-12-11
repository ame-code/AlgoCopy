# 发布 VS Code 扩展（AlgoCopy）到 Marketplace

本文记录如何把 `extensions/vscode` 的扩展公开发布到 VS Code Marketplace。面向发布维护者。

## 现状与背景

- 发布者 ID 是 `reed`：Marketplace 上 `reed` 页面存在，而 `algocopy`、`ame-code` 都不存在。`extensions/vscode/package.json` 的 `publisher` 必须是 `reed`。
- `reed.algocopy` 的 `0.1.0` **曾经发布过，但当前是 Unpublished（未公开/已下架）状态**，所以商城搜索不到、VS Code 里也装不了：
  - 匿名请求 `.../publishers/reed/vsextensions/algocopy/0.1.0/vspackage` 返回 **403 AccessDenied**（`Token /reed/algocopy`），换 `9.9.9` 返回 404（说明 0.1.0 版是登记过的、只是不允许匿名下载）。
  - 对照已公开扩展 `ms-python.python`，同接口返回 200 `application/vsix`。
- 官方文档：Unpublish 后扩展在 Marketplace 和 VS Code 中都不可下载（[Publishing Extensions](https://code.visualstudio.com/api/working-with-extensions/publishing-extension)）。
- 因此"没公开"= 商城中的可用性状态是 **Unpublished**，而不是缺一个"公开开关"。恢复公开需要重新发布一个**新版本**。

## 为什么不要再用 `GalleryFlags`

- 在手工拼的 `extension.vsixmanifest` 里写 `<GalleryFlags>Public</GalleryFlags>` **不会**改变商城可见性；可见性由服务端在发布/下架时决定，本地 manifest 字段不会被当作公开开关。
- `scripts/package-vsix.ps1` 生成的手写 vsix 只适合 **GitHub Release 分发/本地安装**，不要再往里塞可见性字段。本仓库已移除该无效字段，`Publisher` 也已改成 `reed`。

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
5. 发布到 Marketplace（三选一）：
   - **A. CI（推荐）**：GitHub Actions 手动运行 `publish-marketplace`，`version` 填 `<版本>`（不带 v）。工作流会下载该 Release 的 vsix 并用 OIDC 发布。
   - **B. 本地 vsce**：`npx @vscode/vsce@latest publish --packagePath .\dist\algocopy-<版本>.vsix`，按提示完成登录（Entra/凭据）。
   - **C. 管理页手动**：manage -> `reed` -> AlgoCopy -> 上传新的 `.vsix`。

## 验证发布成功

- `npx @vscode/vsce@latest show reed.algocopy` 能看到新版本。
- 匿名下载应恢复 200（当前是 403）：
  `curl -I .../publishers/reed/vsextensions/algocopy/latest/vspackage`
- 浏览器打开 <https://marketplace.visualstudio.com/items?itemName=reed.algocopy> 应正常显示、可安装。

## 备注

- 只想让人能装、不想上架商城也可以：GitHub Release 的 `.vsix` 已是公开可下载，用户用 VS Code 的 **Install from VSIX...** 即可，这不属于"没公开"。
- 若要在管理页确认下架原因，看 AlgoCopy 的 **Availability** 状态与是否收到 Microsoft 的下架通知邮件。
