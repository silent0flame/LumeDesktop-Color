# 设置与账号图标来源

本声明覆盖 `application-settings.js`、`account.js` 和 `titlebar.js` 使用的图标，
包括从 `icons.js` 复用的静态路径。核验日期：2026-09-29。
以下历史相对路径均以只读目录 `H:/refactor/history/lume1.0.1/` 为根。

## Font Awesome Free 7.1.0

- 来源包：`@fortawesome/free-solid-svg-icons`，实装版本 **7.1.0**，不是仅依据依赖版本范围推断。
- 作者：The Font Awesome Team / Fonticons, Inc.。
- 包内版权声明：Copyright 2025 Fonticons, Inc.。
- 官方项目：<https://github.com/FortAwesome/Font-Awesome>。
- 官方许可说明：<https://fontawesome.com/license/free>。
- 版本核验文件：`src/vscode-windhawk-ui/node_modules/@fortawesome/free-solid-svg-icons/package.json`。
- 许可核验文件：`src/vscode-windhawk-ui/node_modules/@fortawesome/free-solid-svg-icons/LICENSE.txt`。

包的许可表达式是 `(CC-BY-4.0 AND MIT)`。其 `LICENSE.txt` 按资源类型区分：

| 资源类型 | 许可 | 本模块使用情况 |
| --- | --- | --- |
| SVG 图标及 JS 文件中的图标数据 | Creative Commons Attribution 4.0 International，简称 **CC BY 4.0** | 仅使用下表列出的静态 SVG 路径 |
| 非字体、非图标的库代码 | MIT | 未引入 Font Awesome 运行时 |
| 字体文件 | SIL OFL 1.1 | 未引入 Font Awesome 字体 |

图标许可全文：<https://creativecommons.org/licenses/by/4.0/>。
MIT 许可说明：<https://opensource.org/licenses/MIT>。
SVG 路径即使来自 JS 包，仍属于图标数据，不能因此改记为仅受 MIT 许可覆盖。

### 使用清单

已逐一核对下面 10 个图标，当前路径和 viewBox 尺寸与历史 7.1.0 包一致。
只调整了显示尺寸、CSS 颜色、`currentColor` 填充和无障碍 SVG 包装，
没有重绘图标，也没有复制 Font Awesome React 组件或运行时。

| 包导出名 | 标准图标名 | 当前用途 | viewBox 尺寸 |
| --- | --- | --- | --- |
| `faSliders` | `sliders` | 设置侧栏：通用 | 512×512 |
| `faUserGear` | `user-gear` | 设置侧栏：用户设置 | 640×512 |
| `faRocket` | `rocket` | 设置侧栏：开机启动 | 512×512 |
| `faInfoCircle`，别名对应 `faCircleInfo` | `circle-info` | 设置侧栏：关于 | 512×512 |
| `faCamera` | `camera` | 账号：更换头像 | 512×512 |
| `faRotate` | `rotate` | 账号：刷新；关于：检查更新 | 512×512 |
| `faRightFromBracket` | `right-from-bracket` | 账号：退出登录 | 512×512 |
| `faCircleUser` | `circle-user` | 用户设置中的未登录账号图标，复用 `icons.js` | 512×512 |
| `faGear` | `gear` | 标题栏：设置，复用 `icons.js` | 512×512 |
| `faMusic` | `music` | 标题栏：音乐，复用 `icons.js` | 512×512 |

原版实际入口：

- `src/vscode-windhawk-ui/apps/vscode-windhawk-ui/src/app/settings/SettingsWindow.tsx`。
- `src/vscode-windhawk-ui/apps/vscode-windhawk-ui/src/app/settings/UserSettings.tsx`。
- `third_party/folia-major/upstream/shared/lume-titlebar/titlebar.ts`。

上述图标的署名为 **Font Awesome Free 7.1.0 by Fonticons, Inc.**，
按 **CC BY 4.0** 使用；来源、许可链接及本模块的展示适配已在本文件列明。

## verse 图形 · 2026-12-31

账号默认图和关于页使用 `ui/assets/verse.svg`。本项目原创黑底三斜杠标志，
由 `tools/verse-icon.cjs` 生成程序和通知图标。标题栏复用同一图像。
`ui/assets/member.svg` 为本项目绘制的四角星徽章。通过 `tools/verse-art.cjs`
在 `account.js` 内嵌 48 px 无损 WebP，SHA-256 为
`200615405be7f5741272cb69d382c80569841df6a2564969fb284d1ef2bebf7b`。
只有宿主报告相应资格时才显示。上述两项按本项目 AGPL-3.0 提供。
请随包保留 `ui/assets/sources/settings-account-icons.md` 和上述第三方署名。
