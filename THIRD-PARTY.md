# 第三方组件

## verse 0.0.1 的分发范围

本版保留上游著作权和组件来源记录。下列历史记录同样涵盖可选的外部组件，并不表示它们随包分发。原品牌图标、受限字体、原版时钟皮肤、原提醒音频、mpv 播放器、任务栏运行文件、微软任务栏框架和配套运行库均不随本源码包提供。

- 原作 Copyright (C) 2026 Lume 作者。修改日期为 2026-12-31。AGPL-3.0 全文见 [LICENSE](LICENSE)。原项目商标、名称和图标不在授权内。
- 材质实现保留 ybouane/liquidglass、iyinchao/liquid-glass-studio 的 MIT 声明及 Kyant0/AndroidLiquidGlass 的 Apache-2.0 声明和修改说明。完整许可见 [LumeGlass.NOTICE](native-rebuild/platform/windows/material/LumeGlass.NOTICE)，构建产物内对应文件为 `verseGlass.NOTICE`。
- mpv 插件使用的接口头文件按 ISC 许可提供，见 [可选组件说明](native-rebuild/packaging/optional-runtimes/OPTIONAL-RUNTIMES.txt)。播放器及其依赖由用户单独取得。
- WebView2 SDK 的许可与通知随构建输出中的加载器提供。请保留各源码目录内的原始许可、版权和修改说明。

- 本版原创图形、时钟排版和归航提示音的生成方式与授权见 [图形和音效说明](native-rebuild/ui/assets/sources/verse.md)。旧文件名用于兼容配置。随包提示音 SHA-256 为 7b58e492cd11c59d02d95a331b05f5f76712519e95b552de584d95c457faa56e。


verse 客户端整体按 AGPL-3.0 发布（见 `LICENSE`）。其中包含的第三方组件按各自许可使用，
许可原文和来源记录随代码放在对应目录（`licenses/`、`*/licenses/`、`*NOTICE*`、`*SOURCES*`、`manifest.json`）。

## 著佐权（copyleft）组件

| 项目 | 许可 | 位置 | 说明 |
|---|---|---|---|
| Folia Major（chthollyphile/folia-major） | AGPL-3.0 | `native-rebuild/ui/music-visualizers/`、`ui/music-effects/reference/`、`ui/music-background/`、`ui/music-material/`；在线音乐协议 `platform/windows/music_online_provider.cpp`、`platform/windows/music_providers/` | 原始源码保存在各目录的 `source/` 下，`manifest.json` 记录哈希；Lume 的改动见各目录 `README.md`/`SOURCES.md` |
| Folia 在线音乐适配器 | AGPL-3.0 | `native-rebuild/music-runtime/vendor/folia/` | 四个平台适配器源码及上游信息见 `music-runtime/vendor/SOURCES.md`，宿主适配位于 `music-runtime/provider/` |
| Mineradio（XxHuberrr/Mineradio） | GPL-3.0 | 星河粒子着色器与几何：`ui/music-effects/reference/`、`ui/music-visualizers/vendor/` | 经 Folia 移植 |
| TranslucentTB 2026.2 | GPL-3.0 | `native-rebuild/vendor/taskbar-runtime/2026.1/` | Windows 11 任务栏核心，独立进程。上游源码提交 `d4636e439865df0a1a1419db408e055740ce5c74`，本包不含运行文件，Lume 补丁 `lume-taskbar-core.patch`，详见同目录 `NOTICE.md` |
| mpv（含 FFmpeg、libplacebo） | GPL-2.0+ / LGPL | 用户自行提供 `wallpaper-runtime/mpv.exe`（不在本仓库） | 壁纸播放器，独立进程。版本：mpv v0.41.0-724-g71ebd0840，FFmpeg N-124864-gf8af47b64，libplacebo v7.365.0。源码见 https://github.com/mpv-player/mpv 、https://ffmpeg.org 、https://code.videolan.org/videolan/libplacebo |
| 组件菜单、颜色选择器、位置编辑器 | GPL（见目录 `LICENSE`） | `native-rebuild/platform/windows/widget_ui/` | 来源见同目录 `SOURCES.md` |

## 宽松许可组件

| 项目 | 许可 | 位置 |
|---|---|---|
| Three.js | MIT | `ui/music-visualizers/vendor/`、`motif-vendor/` |
| PixiJS 及依赖（@pixi/colord、earcut、eventemitter3、ismobilejs、parse-svg-path、tiny-lru、@xmldom/xmldom） | MIT / ISC / BSD-3 | `ui/music-visualizers/lumiere/`、`reference*/` |
| React、react-dom、scheduler、use-sync-external-store、@react-three/fiber、its-fine、suspend-react、react-use-measure、zustand | MIT | `ui/music-visualizers/reference*/` |
| framer-motion、motion-dom、motion-utils、@chenglou/pretext | MIT | `ui/music-visualizers/` |
| tailwindcss、@tailwindcss/oxide、postcss、@babel/parser | MIT | `ui/music-visualizers/reference/` |
| esbuild | MIT | 构建工具 |
| lucide / lucide-react、Feather | ISC / MIT | 界面图标 |
| qrcode | MIT | `ui/music-provider-qr/` |
| Tiptap、ProseMirror、marked、linkifyjs、orderedmap、rope-sequence、w3c-keyname、commander | MIT | `ui/vendor/notes-editor/` |
| KaTeX | MIT | `ui/vendor/notes-math/` |
| lunar-javascript 1.7.7 | MIT | 农历与黄历数据 |
| OpenCC 数据、opencc-js | Apache-2.0 / MIT | 简繁转换 |
| nlohmann/json | MIT | `vendor/nlohmann/` |
| @neteasecloudmusicapienhanced/api 4.41.1 | MIT | 网易云 xeapi 原生移植：`platform/windows/music_providers/netease_playback.cpp`；来源及原许可见同目录 `FOLIA-PLAYBACK-SOURCES.md`、`NETEASE-API-LICENSE.txt` |
| miniz 3.0.2 | MIT | `vendor/miniz/`；仅使用有界 inflate 解压，来源与许可见 `SOURCES.md`、`LICENSE` |
| dr_flac | Public Domain / MIT-0 | `vendor/dr-flac/` |
| ybouane/liquidglass、iyinchao/liquid-glass-studio | MIT | 材质 `platform/windows/material/` |
| macos-minimize-animation（Windhawk 模组） | MIT | 最小化动画 `platform/windows/minimize_animation/` |

## 图标、字体与皮肤资源

| 资源 | 许可 |
|---|---|
| Font Awesome Free 7.1.0 图标 | CC BY 4.0，署名见 `ui/assets/sources/` |
| 历史字体 Allura、Quicksand（未随本版分发） | SIL OFL 1.1 |
| 已替换的历史字体 GeosansLight、Ruthligos、Anurati、Futurist Fixed-width；时钟皮肤 Welfare、Mond、Inside Dream 的布局 | 归原作者所有，来源见 `ui/assets/sources/`；不在 AGPL 授权范围内，再分发前请自行确认其许可 |

## 微软组件

| 组件 | 条件 |
|---|---|
| WebView2 SDK（构建时从 nuget.org 下载） | Microsoft WebView2 SDK 许可 |
| Visual C++ 运行库（`vendor/taskbar-runtime/`） | Visual C++ 可再分发组件许可，见用户自行导入的组件许可 |
| Microsoft.VCLibs.140.00 与 Microsoft.UI.Xaml.2.8 框架（`vendor/taskbar-runtime/2026.1/*/frameworks/`） | 微软原始签名 AppX，按当前用户补齐任务栏启动依赖；来源和哈希见 `FRAMEWORKS-SOURCES.md`，WinUI 许可见 `WINUI-LICENSE.txt` |
