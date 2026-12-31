# verse 0.0.1

![verse 图标](showcase/verse.png)

verse 是 Windows x64 桌面客户端，提供壁纸、桌面组件、Dock 和灵动岛。这个版本改进了玻璃材质在桌面首帧延迟时的显示，也调整了壁纸播放和启动台资源管理。

![verse 首页](showcase/verse-home.png)

首页预览由 Playwright 在隔离浏览器中加载实际页面并模拟宿主状态生成，未连接个人账号或真实桌面。

## 下载与启动

1. 在 [0.0.1 发布页](https://github.com/silent0flame/LumeDesktop-Color/releases/tag/0.0.1) 下载 **verse-0.0.1-Windows-x64.zip**。需要源码时下载 **verse-0.0.1-Source.zip**。
2. 准备 Windows 10 或 11 x64 和 Microsoft Edge WebView2 Evergreen 运行时。先退出旧实例，将整个压缩包解压到本人可写的全新本地文件夹，例如 `%LOCALAPPDATA%\Programs\verse\0.0.1`。请保留原有目录结构，避免覆盖旧安装。
3. 双击解压目录中的 **verse.exe**。同一 Windows 会话只能运行一个实例。程序校验随包组件，缺少文件或混用其他版本时，请重新完整解压。只复制主程序无法启动。

玻璃效果取决于系统版本、图形设备和捕获权限。遇到不支持的环境或权限受限时，部分效果可能不可用。请勿同时使用多个程序控制任务栏。

设置与本地壁纸默认保存在 `%LOCALAPPDATA%\silent0flame.verse`。

## 登录、开机启动和更新

- 首次使用无需登录。此版本未接入上游账号服务，依赖该账号授权的内容或功能可能不可用。第三方音乐和媒体服务仍受各自的登录、授权及付费条件限制。
- 新用户默认不开启开机启动。可在设置中开启“开机时自动启动 verse”，在登录 Windows 后自动启动。已有的 verse 设置或启动项可能影响实际状态。移动或删除便携目录前，建议先在设置里关闭开机启动并从托盘退出。
- 本版未接入自动更新，请到发布页获取新版本。

## 按需启用

| 需求 | 处理方式 |
| --- | --- |
| 常规静态图片和桌面组件 | 直接运行客户端。 |
| 视频壁纸 | 按包内 `OPTIONAL-RUNTIMES.txt` 获取指定的 mpv x64 压缩包并校验，再使用随包 `Import-Runtime.ps1` 导入。 |
| Windows 11 任务栏透明 | 可以关闭内置透明功能，单独使用官方 TranslucentTB。需要内置联动时，仅可导入已有且有权使用的匹配组件。 |

导入前请从托盘退出程序。播放器和任务栏核心均不随包提供。详见[可选组件说明](native-rebuild/packaging/optional-runtimes/OPTIONAL-RUNTIMES.txt)。

## 源码与许可

[构建方法](BUILDING.md) · [变更说明](CHANGELOG.md) · [第三方声明](THIRD-PARTY.md) · [源码仓库](https://github.com/silent0flame/LumeDesktop-Color/tree/0.0.1)

本项目基于 [HloongDev/Lumedesktop 1.1.7](https://github.com/HloongDev/Lumedesktop/tree/a0435a714804e553391f0d1aa25cfaed06e42820) 独立修改，修改日期为 2026-12-31。原作 Copyright (C) 2026 Lume 作者。verse 与上游无官方关联，原名称、标志及图标的权利归原权利人所有。源码中的历史标识用于接口兼容或来源说明。

本程序依照 [GNU Affero General Public License 第 3 版](LICENSE) 发布，不提供任何担保。第三方组件按各自许可使用，修改和分发时请保留相关版权、许可与修改说明。
