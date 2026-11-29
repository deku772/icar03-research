# iCAR 03 Android 9/11 全屏与窗口边界兼容验证

日期：2026-11-29

来源：03 系列全屏诊断工具、03地图、03投屏和 03桌面的车机窗口研究。

状态：iCAR 03 Android 9 的窗口对照已形成；Android 11/API 30 部分为兼容性诊断模型和独立探针边界，不能写成 03T 实车全部通过。

## 1. 全屏问题先分层

“全屏失败”至少可能发生在五层，修复层级不能只由 Android 版本号决定：

1. **窗口请求**：主题、`FLAG_FULLSCREEN`、系统栏 flags 和 Insets 请求是否发出。
2. **任务与窗口边界**：Activity 是否拿到整块 display，是否被车机放进嵌入窗口、freeform 或系统多窗口。
3. **Insets 与 View frame**：根布局、地图面板和 UI Surface 的实际 frame 是否覆盖预期区域。
4. **独立 Surface**：Surface 的 layer、crop、buffer、Z 序和代际是否跟随 View 布局。
5. **native 地图视口**：native layout 和 `surfaceChanged` 最终拿到的宽、高、DPI、Surface 代际是否正确。

系统栏消失只能证明窗口请求的一部分生效；Activity 处于 `RESUMED` 只能证明生命周期状态；View 布局变大也不能证明独立地图 Surface 和 native viewport 已经同步。

## 2. 可重复的阶段顺序

独立诊断探针按同一窗口生命周期依次执行：

| 阶段 | 目的 |
| --- | --- |
| 原窗口 | 记录当前窗口作为恢复对照 |
| Android 沉浸模式 | 观察旧沉浸式系统栏请求是否扩大实际窗口 |
| 03地图沉浸方式 | 在车机已有地图窗口方案下观察实际边界 |
| 03投屏独立全屏任务 | 观察独立任务是否能覆盖完整 display |
| 03浏览器式全屏边界 | 用浏览器类 freeform 边界验证另一种窗口占用路径 |
| 恢复原窗口 | 确认退出后窗口位置、大小和系统栏恢复 |

每个阶段的状态都要记录为“全屏”或“窗口”，同时保留实际可观测参数；按钮文案不能替代窗口边界证据。

## 3. 稳定采样合同

为了避免把过渡帧写成最终结果，当前诊断使用固定的最小稳定规则：

- 启动或切换后先等待约 350 ms。
- 之后约每 300 ms 采样一次。
- 连续 3 次窗口读数一致，才认定该阶段稳定。
- 单阶段最多采样 7 次。
- 单阶段约 5 s 内没有建立稳定读数时，记录失败或缺口，不猜测成功。

窗口读数至少应包含：

- 左、上、右、下边界。
- displayId、windowingMode 和窗口类型（能力允许时）。
- 系统栏／Insets 状态。
- 根 View 和关键 Surface 的宽高。
- Activity、Surface 的创建／变更／销毁顺序。
- 该字段是否来自真实平台、独立探针还是用户视觉确认。

## 4. iCAR 03 实测对照

在 iCAR 03 车机上，原窗口和前三个阶段都观察到右侧标准窗口，尺寸为 **1230×810 像素**。03投屏式独立任务和 03浏览器式全屏边界达到 **1920×1080 像素**，结束后回到原窗口。

这组结果能说明：

- Android 沉浸式 flags 自身不一定能把车机嵌入窗口扩展为整块 display。
- 独立任务或特定 freeform 边界可能拥有不同的窗口权限和显示范围。
- “全屏按钮已切换”不能替代实际边界检查。
- 退出路径必须验证原窗口位置、尺寸和系统栏，而不是只验证 Activity 没有崩溃。

这组结果不自动说明所有 iCAR 03 固件、03T 或其它车机都具有相同边界；其它车型和固件必须按同一阶段重新采样。

## 5. Android 9 到 API 30 的判断顺序

### 5.1 先核对实际窗口

先取 task/window bounds、displayId、windowingMode、window type 和系统栏归属，再检查 View frame。不要先因为系统是 Android 11 就提升 target、替换全部沉浸式代码或复制另一套地图实现。

### 5.2 再核对 Insets 和布局

如果 Window 请求完整但根 View 仍少了系统栏高度，重点检查 Insets owner、`decorFitsSystemWindows` 和消费时机。如果 task 本身只有局部 bounds，普通 fullscreen flag 不能把局部 task 变成整块 display。

### 5.3 独立 Surface 单独核对

两条 `SurfaceView` 属于独立合成层。父容器的宽高、translation 或布局成功，只能证明 Java View 树变化；仍需要核对 Surface 的 layer、crop、buffer、Z 序和 `surfaceCreated/Changed/Destroyed` 生命周期。

如果 View frame 正确但画面铺满、裁切、黑屏、拉伸或保持旧尺寸，应把真实 Surface 尺寸和 native viewport 回调一起记录。

### 5.4 最后处理 OEM 和非 SDK 证据

Android 9 起非 SDK 接口限制逐步加强，但 target 版本本身不能证明某个私有接口一定可用或一定失效。只有出现具体的 `hiddenapi`、`NoSuchMethod`、`IllegalAccess`、Binder、EGL、Surface 或 native viewport 错误，并且能和调用时序对应，才将其列为兼容性修复点。

## 6. 独立探针的边界

独立探针适合验证旧系统栏 flags、`decorFitsSystemWindows` 两种路径、窗口 bounds、根 View frame 和双 Surface 生命周期。它不能直接读取另一个 APK 的 Activity View、完整 WMS 窗口栈、SurfaceFlinger layer 或地图 native viewport。

因此报告分为五类：

- `device`：车型、Android 版本、固件和显示基线。
- `probeRuntime`：探针自身的窗口、Insets、View 和 Surface 采样。
- `mapPackage`：地图包能公开或由同包诊断构建提供的字段。
- `userEvidence`：车主看到的实际全屏／窗口结果和恢复结果。
- `gaps`：当前方法无法读取或尚未验证的字段。

缺少字段必须写成 `unsupported` 或 `not-tested`，不能把缺少读取权限解释成“没有问题”。

## 7. 与多应用窗口协作的关系

窗口边界研究需要和表面占用租约、全屏接管和渲染器生命周期一起看：

1. 要占用完整 display 的应用先声明全屏占用意图。
2. 被占用的歌词或面板层先释放或收缩自己的 Surface。
3. 目标窗口和 renderer 输出都确认后，再退出原来的浮窗或任务。
4. 会话断开时只释放当前会话的输出，保持用户选择的窗口模式。
5. 应用死亡、连接断开或恢复失败时，租约和 Surface 必须可释放，不能留下遮挡层。

“请求已发送”只能证明调用发出；`bounds_applied`、Surface 输出确认和恢复结果才是运行验收证据。

## 8. 车机复测清单

### 自动或探针可完成

- 每个阶段能否在超时内建立 3 次一致窗口读数。
- 目标边界、displayId、windowingMode、Insets 和 View frame 是否互相一致。
- 双 Surface 的创建、变更、销毁顺序是否与窗口切换一致。
- 返回、HOME、重建和再次进入后是否出现旧 Surface 或旧 native 回调。
- 失败时是否保留原窗口、释放租约并明确记录缺口。

### 车主现场确认

- 原窗口进入沉浸式、地图全屏、投屏独立任务和浏览器式边界后的实际画面。
- 每个阶段退出后是否回到原来的位置和大小。
- 系统栏、地图画面、内容区和触摸区域是否都覆盖预期范围。
- 车辆切换到其它固件或车型后，记录是否仍满足同样的窗口合同。

## 9. 证据边界

本文保留车机型号、固件、车机包名、窗口参数、车机侧日志字段和车机复现方法。个人开发机、个人云端、账号、绝对路径和本地运行痕迹不作为公开证据。密码、私钥、令牌、签名材料和可直接登录的会话内容永不公开。

Android 11/API 30 的静态兼容结论和独立探针结果不能替代 03T 实车窗口、SurfaceFlinger 和 native viewport 证据；不同设备必须继续按本报告的阶段和字段采样。
