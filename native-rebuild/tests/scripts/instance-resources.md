# 整组常驻内存与交互基准

在仓库根目录使用 Windows x64、PowerShell 7.2+。脚本不启动、停止或操纵客户端，不发送输入，不读标题、命令行、配置或屏幕内容。先离线复验。只有集成测试在隔离环境准备好实例后才用实时入口。

## 离线自测和复算

```powershell
pwsh -NoProfile -File ./native-rebuild/tests/scripts/test-instance-resources.ps1
$measure = './native-rebuild/tests/scripts/measure-instance-resources.ps1'
# 复算本人在隔离环境生成的测试记录
& $measure -Prefix ./build-artifacts/instance-benchmark/A01-tray/capture
```

## 完整客户端对照的前置条件

完整对照需要独立的 Windows 交互登录会话、专用测试账户和该会话正常工作的 Explorer 桌面。测试会话必须能持续合成画面，不切走、锁定或控制现用桌面。优先用独立测试机或已有的隔离 VM。在相同测试系统内比较 A/B，若显卡、虚拟显示器、合成路径、会话类型、分辨率或刷新率与目标机不同，结果单列，不能宣称目标机达标。

| 必查项 | 原因及操作 |
| --- | --- |
| 入口与命名对象 | 仅在专用系统由驱动直接运行对应 Release 的 `LumeShell.exe --tray-only`，保存真实进程对象。生产入口 `apps/shell/desktop_application.cpp::RunDesktopApplication` 先取 `Local\LumeNativeShell1021`。已有实例时托盘请求可直接返回成功，其他入口可能激活旧窗口。私有桌面仍会共享同一会话的互斥量和 `Local\Lume.Dock.Slots.v1`。启动即退出、托盘未建立或所属 PID 不符须作废，不能改找同名进程。 |
| 配置与数据 | `platform/windows/shell_activation.cpp` 没有独立 profile 开关。生产入口会应用待迁移数据，`local_settings_file_store.cpp` 会检查 HKCU 下的 Software\\Lume、程序旁 Data 和 LocalAppData 下的 Lume。管理页按系统已知文件夹取 Lume\\WebView2，壁纸还有独立目录。只复制程序或重定向临时环境变量不足以隔离。每次用相同的纯合成测试环境快照，含专用 HKCU、桌面项目、额外缓存、壁纸目录和无待迁移的配置，禁止从现用账户取数据。 |
| 任务栏核心 | 同一会话不得已有 LumeTaskbarCore 或 TranslucentTB。核实 `platform/windows/taskbar/taskbar_port.cpp` 要求的真实 Explorer 的 Shell_TrayWnd、`Local\Lume.NativeTaskbar.Owner.v1` 归属及透明效果。检查已校验的 payload 和实际暂存到测试数据目录 `native-taskbar-runtime/2026.1/x64` 的核心哈希，确认 core-status 关联本轮 Shell、核心和 Explorer，核心就绪且效果有效。路径在主程序目录外也要计入。不可将独立核心测值拼到 Shell 的其他时点。 |
| 组件与媒体 | 核实 `lifecycle.Restore()` 完成，同一配置的 Dock、启动台、灵动岛、原生组件、静态壁纸宿主及材质实际工作。合成单屏参考可用 2560×1600、144 DPI。两个可见组件类窗口不等于两个独立组件，须核对测试清单。系统媒体会话和音频端点保持一致，静音无播放与合成媒体事件分轮记录。若测试系统缺少媒体、任务栏、图形捕获或硬件加速能力，记录功能缺口。 |
| 验证替身 | `tests/unit/product_resource_probe.cpp` 可对比显式路径的组件和管理页生命周期。`verification=true` 会关闭真实任务栏系统效果，改变媒体、桌面监测和 WebView 配置。独立 Dock、画布、壁纸和任务栏夹具只作局部差分。它们的数值不能组成真实整组。 |

## 采样与交互时序

1. 仅在隔离测试会话和合成配置中进行，采样器与目标须在同一桌面。独立桌面未必隔离 Explorer、全局热键、任务栏和持久配置。涉及这些功能时使用独立测试系统或 VM，禁止动现用实例。缺少完整桌面功能的 probe 结果单列。
2. A 使用已记录的基线 SHA，B 使用候选 SHA，分别干净构建 Release。记录 SHA、工具版本、实际 DLL/核心哈希、Windows/驱动、DPI、刷新率、分辨率、供电和背景负载。固定单屏、合成静态壁纸、组件、灵动岛、Dock 图标与材质、动画、任务栏、WebView2 版本、缓存初态和相同画质。不要修剪工作集。停止并行构建后串行测量。
3. 让隔离驱动启动本工作区 `build-artifacts` 下的 LumeShell，使用相同托盘参数、独占测试数据目录，每轮从相同状态预热相同时间（建议 120 秒）。传入驱动持有的目标进程对象 `$app` 的 PID 和启动 FILETIME。采样器不会按名称自动选取实例。每个场景使用新运行名和独立实例。

```powershell
$measure = './native-rebuild/tests/scripts/measure-instance-resources.ps1'
$params = @{ RootId=$app.Id; StartFileTime=$app.StartTime.ToFileTimeUtc() }
$r = & $measure @params -Scenario tray -Run A01-tray
$r | Select-Object samples,seconds,gapSeconds,stableMemory,reasons
$r.phases.stable | ConvertTo-Json
# 换到相应轮次的实例，更新 $params，驱动按下表执行动作。
# $r = & $measure @params -Scenario launchpad -Run A01-launchpad
# $r = & $measure @params -Scenario settings  -Run A01-settings
# $r = & $measure @params -Scenario dock      -Run A01-dock
# 可另起一对 A/B 加 -Gpu，保持两侧开销一致。
```

输出在 `build-artifacts/instance-benchmark/<Run>/`，拒绝覆盖。驱动等 `start.txt` 出现且能解析，取其中首个性能时间戳为零点。每秒采一次，托盘约 65 秒。交互约 120 秒，前 10 秒空闲，[10,40) 秒操作，[40,55) 秒冷却，55 秒起恢复观察。界面动作由独立测试驱动在私有桌面针对测试窗口合成，禁止移动真实指针、夺焦点或模拟全局按键。

| 场景 | 相对秒数与操作 | 驱动完成判据 |
| --- | --- | --- |
| tray | 全程保持托盘 | 不发动作 |
| launchpad | 11、17、23、29、35 打开，分别 3 秒后关闭 | 可见、材质就绪且动画结束，关闭后隐藏且动画结束 |
| settings | 11、26 打开同一设置页，21、36 关闭 | 首屏内容可交互，关闭后管理窗口不可见 |
| dock | 11、17、23、29、35 对同一图标悬停，分别 3 秒后移出 | 放大稳定，移出后恢复原尺寸 |

驱动按顺序写入同目录 `capture-actions.csv`，在 55 秒前完成。每次请求一行，记录 UTC ISO 8601 请求与完成时刻，超时留空完成列。下例仅示意格式，不能用于填补实测缺口。启动台和设置用 open/close，Dock 用 hover/leave。

```csv
action,requestUtc,readyUtc
open,2026-01-01T00:00:11.000Z,2026-01-01T00:00:11.185Z
close,2026-01-01T00:00:14.000Z,
```

本脚本负责采样及汇总，不自带 UI 驱动。动作缺失或超时会标为 `incomplete-actions`。检查实际动作时序、完成数、可见状态和画质，1 Hz 窗口采样无法证明逐帧呈现或 Dock 缩放。可另在隔离桌面运行仓库已有的 `lume-dock-launchpad-lifecycle-probe.exe <新输出目录>`，两侧使用相同批次、图标、材质与刷新率，核对 report.json 的 passed、failures、openings、dock_hovers、batches_measured 帧间距和资源回收。该 probe 会创建窗口，消息间距不能代表 GPU 实际呈现时间，probe 的进程内快照不可加到整组数值。

## 整理与判定

- 原始 `capture-process.csv` 按匿名实例保留计数，`capture-state.csv` 记录每时点应有成员数和目标可见窗口计数，`capture-totals.csv` 为逐点整组和，`capture-summary.json` 按全程、阶段和连续相同身份段列出统计。可用 `& $measure -Prefix ./build-artifacts/instance-benchmark/A01-tray/capture` 重算。出现异常或中断时不使用残缺目录。
- 同一批 `Win32_PerfRawData_PerfProc_Process` 的 Timestamp_Sys100NS 必须一致。按 PID 和创建时间追踪后代，子进程不得早于父进程。已确认的后代在父进程退出后继续计入，未知后代也计入。树外 WebView2 不凭名称纳入。新出现且无法确认归属的树外已知助手、mpv 或父链缺失的 WebView2 触发人工复核。采样无法排除两点间短命进程、首次发现前已脱离的进程或系统宿主代做的开销。集成前核查隔离实例的进程谱系、独占配置和播放器归属，归属不全不判通过。
- 每个时刻按实例只加一次字节，再对样本取算术均值、升序第 ceil(0.95×n) 项和最大值。1 MB = 1,000,000 字节，1 MiB = 1,048,576 字节。WorkingSetPrivate 为驻留专用页，PrivateBytes 为私有提交，WorkingSet 含共享页。各指标分看，不相加。不得把分进程峰值、模块声称的降幅、同一进程内多个统计或 GPU 共享内存再次计入。
- CPU 用相邻同阶段、同成员的 PercentProcessorTime 增量除以实际时间增量，单核满载为 100%。可选 `-Gpu` 取同批成员邻近时刻的 GPUProcessMemory 专用/共享字节和 GPUEngine 利用率，合并同一物理引擎后取最忙者。GPU 计数器有刷新延迟和额外查询开销，不能视作与内存原子同步。缺测、成员变化处的 CPU 差分等均留空，各项看 count 和 samples。未覆盖的点不得补零。
- `stableMemory=below` 要求完整稳定段至少 61 点、跨度至少 60 秒、无超过 2 秒的采样间隔、稳定成员和对应托盘状态、整组每个稳定点均严格小于 **100,000,000 字节**。门槛按未舍入的峰值判断。`at-or-above` 未达标。`inconclusive` 按 reasons 排查后重测，保留异常轮次。交互峰值、恢复段和空闲分开报告，不能裁掉高点拼接。
- 建议按相同场景交替进行至少三对 A/B，每轮单列均值、p95、峰值、覆盖率与间隔，计算同对 B−A 及跨对范围。不合并不连续轮次。并行负载、系统更新、驱动及预热偏差单独注明。检查交互时延、失败次数、帧间距、CPU/GPU、私有提交与恢复残留。缺测或差异落在噪声内时保留不确定性。只有功能、配置、画质、归属和交互均经核实且各轮稳定段都达标，才可报告整组达标。
- 每轮结束后，仅在测试系统内从测试托盘正常退出。按驱动保留的进程对象确认 Shell、任务栏核心和各助手退出，任务栏效果及桌面恢复，所有文件写完。若发现脱离进程或恢复失败，保留日志并停止下一轮。不要通过同名进程清理或强停来准备下一轮。用相同快照重新准备下一轮。
