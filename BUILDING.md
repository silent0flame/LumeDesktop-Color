# 从源码构建 verse 0.0.1

在 Windows 10 或 11 x64 安装 Visual Studio 2022 的 C++ 桌面开发工具，包括 MSVC v143 x64/x86、Windows SDK（含 C++/WinRT 和 Graphics Capture 头文件）、CMake 3.25 或更新版、Ninja，以及 Windows PowerShell 5.1。最小化动画需要两种位数的工具链。运行图形界面还需要 WebView2 Evergreen。

请将源码解压到较短的全新本地目录。使用 **x64 Native Tools Command Prompt for VS 2022** 进入包含本文件的目录，运行 `rebuild.cmd`。脚本只构建客户端。等价命令如下。

```bat
chcp 65001
cd native-rebuild
cmake --preset windows-release -B ../build-artifacts/verse-release
cmake --build ../build-artifacts/verse-release --target LumeShell --parallel 6
```

`LumeShell` 是 CMake 内部目标，对应程序为 `build-artifacts/verse-release/verse.exe`，路径从源码根目录算起。构建会生成辅助程序、材质库、着色器、流媒体插件、UI 及组件校验清单。请保留输出目录结构。界面或组件发生变化后须重新构建主程序。

首次配置时，`cmake/WebView2Sdk.cmake` 从 NuGet 下载 Microsoft.Web.WebView2 1.0.2903.40 并验证 SHA-256。离线构建前可预先将匹配的原始 nupkg 放到 `build-artifacts/dependencies/webview2-1.0.2903.40/sdk.zip`。无需安装 Inno Setup，勿运行旧安装器、签名或通知注册工具。请勿在构建输出目录中导入可选运行库。

## 材质回归测试

从 `native-rebuild` 目录运行以下命令。测试需要 D3D11 和 Windows 图像解码组件。

```bat
cmake --build ../build-artifacts/verse-release --target lume-material-surface-feed-test lume-static-wallpaper-image-test lume-material-shader-test lume-material-studio-shader-test
ctest --test-dir ../build-artifacts/verse-release --output-on-failure --no-tests=error -R "^lume-(material-(surface-feed|shader|studio-shader)|static-wallpaper-image)-test$"
```

## 打包 Windows x64 便携版

构建成功后，在 **native-rebuild** 目录打开 PowerShell 5.1 或 7。输出目录必须尚不存在。脚本核对主程序的版本、架构、图标、音效、组件和 UI 校验清单，然后复制两份相同的界面文件。

~~~powershell
.\tools\package-verse.ps1 -BuildDirectory ..\build-artifacts\verse-release -OutputDirectory ..\build-artifacts\dist
~~~

输出位于 **build-artifacts/dist/**，包含便携目录、SHA256SUMS 和 **verse-0.0.1-Windows-x64.zip**。请完整解压后运行 **verse.exe**。若需单独核验素材，可以用 Node.js 24 在 **native-rebuild** 中执行以下离线测试。

~~~bat
node --test ui/tests/release-version.test.js
~~~

请优先使用发布的源码 ZIP，保持文本原有行尾。界面校验值按文件原始字节生成。工具链、编译时间戳及签名可能影响生成文件的字节。

## 运行与归属

本版使用便携目录。可选播放器和任务栏核心的获取与核验见 [OPTIONAL-RUNTIMES.txt](native-rebuild/packaging/optional-runtimes/OPTIONAL-RUNTIMES.txt)。在线音乐的独立适配器源码、上游记录和固定依赖见 `native-rebuild/music-runtime/`。旧版注册和安装流程不属于本版构建步骤。
