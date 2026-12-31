# verse 0.0.1 图形和音效来源

2026-12-31 独立版本更改。此处列出的原创设计及生成代码按本项目 AGPL-3.0 提供。
复现时在仓库根目录使用 Node.js 和 sharp 0.35.6，音效使用 Python 3 标准库。

* `node native-rebuild/ui/tools/verse-icon.cjs` 直接栅格化 `ui/assets/verse.svg`。
  纯黑圆角底上三道 45° 白杠，中心穿过左下圆角，两侧分别延伸至顶部和右边。
  生成 `showcase/verse.png`、`packaging/lume.ico`（16、20、24、32、40、48、64、96、128、256 px）、
  Windows 通知标识 44、50、150 px 图、通知入口和原生动态岛单色导航图。
  部分路径沿用历史资源 ID，供 RC 和宿主查找。
* `node native-rebuild/ui/tools/verse-art.cjs` 从几何路径绘制应用导航、Dock、
  展开组件、动态岛工具、消息及关怀图标，并从 `member.svg` 导出内嵌会员徽章。
  消息与平台标识使用抽象信封、气泡、音符，平台名仅用于区分服务。
  `dusk.svg` 是原创暮光山水，用于预览、相册封面、音乐背景和静态音乐卡。
  `black-texture.webp` 由参数曲线生成。
* 同一脚本同时替换 Folia 源树和 `ui/music-visualizers/reference-next/assets`
  的 15 张几何头像和 9 张表情，并同步前端生成清单中的字节数和 SHA-256。
  文件名保留原打包引用。Folia 上游署名、代码和依赖许可见各自目录。
* `python native-rebuild/ui/tools/homeward.py` 生成归航通知音。
  PCM 44.1 kHz、16 位双声道、6.5 秒，整秒五个水滴计数，随后一声较长提示。
  无录音、采样、配乐或角色台词。文件名与样式键仅为旧配置及宿主协议兼容。
* 晨汐、岸线、灯塔是新设计的时钟排版，仅引用 Windows 系统字体。
  时钟不附带字体。公式编辑器保留独立 KaTeX 包中的 WOFF2 和其
  `ui/vendor/notes-math/LICENSE.txt`、`manifest.json`。
* 紧凑组件使用既有 Lucide 图标和 `icons/island-compact/LUCIDE-LICENSE.txt`。
  其它静态组件卡由项目原生绘图生成，见 `island-styles/SOURCES.md`。
  保留 Font Awesome、Lucide、Folia、Three.js 等各自的许可证和署名。
  视觉效果的雨滴数据图分别随 Folia 效果源码和 MIT 授权的 Nebbia 资源提供。

* 仓库 `showcase/verse-home.png` 和 `showcase/verse-about.png` 是在本地隔离浏览器
  设置 `LUME_UI_BROWSER_TESTS=1` 和 `VERSE_CAPTURE=1`，使用 `ui/tests/verse-browser.test.js` 加载实际页面与模拟宿主状态得到的界面截图。
  未连接个人账号、真实桌面、在线目录或远程图片。不是原生窗口截图。
