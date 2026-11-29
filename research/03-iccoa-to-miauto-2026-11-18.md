# ICCOA Carlink 社区 APK 理念分析 → 移植到 MiAuto

日期：2026-11-18
分析对象：`D:\Icar03\ICCOA Carlink.apk`（车机端 demo，`com.ucarhu.demo` v1.5.3）
目标项目：`D:\Icar03\.temp\MiAuto\source`（自研 MiAuto）

## 一、社区给的参数，到底属于哪一端

用户转述的"最佳适配办法"有 5 条。先分清归属，否则会像一开始那样改错端：

| 社区说法 | 归属 | 车机端能否改 | 依据 |
|---|---|---|---|
| 无线帧率改 30 | 车机端声明（UCarConfig.setFps） | ✅ 能 | demo `fpsByUser`，默认 60 |
| QP max 改到 15+ | **手机端编码侧** | ❌ 不能 | 全 APK 的 smali + libovmsink.so 里都没有 QP 参数 |
| 音频改蓝牙模式 | 主要手机端；车机端只能"声明支持蓝牙音乐" | ⚠️ 部分 | demo `support_bt_music` 只是声明位；SDK stub 无音频声道 API |
| 投屏 1920×988（988 是分水岭） | 车机端声明（setVideoDisplayHeight） | ✅ 能 | demo `heightByUser`=988 |
| 蓝牙模式下导航声道不勾 | 手机端设置 | ❌ 车机端无此 API | 车机端无 navi channel 开关 |

**结论**：真正能从车机端移植的只有两条——**帧率 30** 和 **992/988 编码画布高度**。QP max、蓝牙音频切换、导航声道都是手机端的事。

## 二、这个 demo 真正值钱的三条理念

反编译 `SDkCfgUtils` / `DisplayUtils` / `CfgUtils` 后提炼：

### 理念 1：配置驱动（所有 SDK 参数从 sp 读，不写死）
- `CfgUtils` 用 `SharedPreferences("test")` 集中存取。
- `SDkCfgUtils.initEmulatorConfig()` 把 sp 里的 `fpsByUser` / `widthByUser` / `heightByUser` / `navi_channel` / `support_bt_*` 读进静态字段。
- `initUCarSDK()` 再把这些字段灌进 `UCarConfig.Builder`。
- **价值**：改参数不用改代码/重编译，test 不同值只需改 sp。

### 理念 2：screen 与 videoDisplay 解耦（最关键，社区"988 高清"的来源）
demo 的 `initUCarSDK()` 里两条分支都体现：
```
setScreenWidth/Height       = mFullDisplayWidth/Height   // 车机物理/协商画布
setVideoDisplayWidth/Height = expected × rate            // 期望编码画布
```
- `setScreen*` 告诉手机"车机屏幕多大、UI 按什么铺"。
- `setVideoDisplay*` 告诉手机"视频流按多大分辨率编码"。
- **这俩不是一回事**。社区发现 1920×1080 改成 1920×988 更清晰，改的就是 videoDisplay——OPPO 车机端按这个高度走编码档位，988 命中了高清档。

### 理念 3：getWhRate 宽高比 + 上限约束
`DisplayUtils.getWhRate(w,h)` 返回缩放系数 rate，取几个约束的最小值：
- `getVideoRate()`：sp 键 `width_height_rate`，默认 1.0（可配）；
- `1280 / min(w,h)`：保证短边不低于某下限；
- `1920 / w`、`1920 / h`：任一边不超过 1920。
最终 `videoDisplay = expected × rate`。这是一套"用户填任意期望宽高 → 归一化到合法区间"的通用算法。

## 三、MiAuto 现状对照（移植前）

MiAuto 其实已经实现了 demo 的大部分理念：

| demo 理念 | MiAuto 现状 | 代码位置 |
|---|---|---|
| 配置驱动 | ✅ 已有，`mi_auto_lowend` sp | `Settings.kt` / `IccoaManager.PREF_FILE` |
| 帧率可配 | ✅ 已有 castFps 30/60 | `castFps()` + 设置页 |
| 分辨率档 | ✅ 已有 2K/1080p（比 demo 更完整） | `applyResolutionCap()` |
| HEVC/低延迟/POINav | ✅ 已有 | `buildConfig()` |
| **screen/videoDisplay 解耦** | ❌ **缺**：`setScreenSize()` 里 `videoW=w; videoH=h`，两者永远相等 | `IccoaManager.setScreenSize()` |

**唯一但关键的缺口**就是理念 2——因为两者绑死，社区说的 988 在 MiAuto 上完全没有落点。

## 四、移植到 MiAuto 的实现（本次改动）

设计原则：**最小侵入**。MiAuto 的 `videoW/videoH` 被触摸映射（UIBC）、`SurfaceBindPolicy`、castRetry 等多处当"协商画布"基准引用，直接改它会连带破坏触摸坐标。因此新增独立字段，只喂给 `setVideoDisplayWidth/Height`。

改动清单：

1. **`IccoaManager.java`**
   - 新增 `encW/encH`（编码画布），与 `videoW/videoH`（协商画布）分离。
   - 新增 `computeVideoDisplay()`：demo `getWhRate` 的等价移植。默认 enc=screen（零行为变化）；仅当 `cast_video_height>0` 时把编码高度设为该值、宽度按屏幕宽高比等比推算、夹到 [2,1920] 且取偶数。
   - `buildConfig()`：`setVideoDisplayWidth/Height` 改用 `encW/encH`，`setScreenWidth/Height` 仍用 screen。
   - 新增常量 `PREF_CAST_VIDEO_HEIGHT`。
   - 音频：SDK stub 确认无蓝牙音频/导航声道 setter，车机端改不了，文档说明，不动代码。

2. **`Settings.kt`**
   - 新增 `castVideoHeight`（0=跟随，>0=覆盖，默认 0），与 castFps/castResolution 同家。

3. **`fragment_home.xml` + `HomeFragment.kt`**
   - 主页加两个快捷开关（移植 demo 的"配置驱动 UI"思路）：
     - 投屏帧率 30/60（写 `castFps`，下次连接生效，不打断当前会话）；
     - 编码高度"跟随屏幕 / 988 高清"（写 `castVideoHeight`，调 `reinitForResolution()` 拆 SDK 重建画布，重连生效）。
   - 字符串加到 `diauto.xml`（默认/简中/繁中）。

编译验证：`./gradlew assembleGithubRelease --offline` 通过；反查 dex 确认 `computeVideoDisplay`、`cast_video_height`、主页两个 toggle 全部落地。

## 五、为什么没有整搬 demo 的 getWhRate 缩放

demo 的 rate 缩放是给"用户填任意期望宽高"做归一化的。MiAuto 已有独立的"分辨率档"机制（`applyResolutionCap`，2K/1080p 等比缩放）在做同类的事。两层缩放叠加会互相打架。所以只借它"screen 与 videoDisplay 分离"的核心理念，缩放仍交给现有档位。

## 六、验证方法（实机）

1. 主页"投屏帧率"选 30、"编码高度"选 988。
2. 重连手机（编码画布 SDK init 时定死，必须重连）。
3. 看 logcat 过滤 `IccoaManager`，应出现：
   - `编码画布解耦：screen 1920x1080 → videoDisplay 1710x988`
   - `投屏帧率 = 30fps`
4. A/B 对比 1080 与 988 的清晰度；不清晰就把编码高度切回"跟随屏幕"。

## 七、附带产物说明

- `ICCOA-Carlink-FPS-SWITCH.apk`：早期误解需求时魔改的 demo 包（启动页加 FPS 按钮），**非本次交付重点**，可忽略/删除。
- 本次正式产物：MiAuto 重新编译的 release 包（含上述改动）。

---

## 八、实测结果与回退（2026-11-18 晚，最终状态）

**实机 A/B 结论：988/30 与 2K/60 观感无区别，仍然卡。** 据此回退。

### 日志分析（车机 10.66.168.197，log-mi-auto.txt 18:32–18:35）
- 音频刷屏 `UCar_AudioPlayer: play faster when remain data: 238080, and try increase buffering`（1076 条 / 134 秒，每 80ms 一条）。反编译 `AudioPlayerV2$PlayThread` 确认：这是 `remainBytes > mFastBufferingBytes` 时的自适应 `setSpeed` 加速消费，`remain data` 恒定 238080（满缓冲）——**SDK 稳态行为，不是音频断流，也不是卡顿主因**。
- 视频解码在 native 层（`libovmsink.so`），Java logcat 侧无帧率/丢帧日志。MiAuto 默认 `logSource=LOGCAT`，但车机 logcat 缓冲被系统日志刷屏，冷启动瞬间的参数日志被冲掉，未能直接读到 fps/videoDisplay 值。

### 根因判断
`IccoaManager.java` 原注释早已写明：**"无线下手机端编码器仍会自适应降档（重负载时见过 736×416），协商画布只是上限基准，不是保证值"**。
- 988 高清是 **OPPO 官方车机 demo + OPPO 手机 Car+** 配合才生效的组合；换小米 CarWith / 其他手机，车机端上报的 videoDisplay 高度手机端未必采纳。
- QP max（编码质量）、蓝牙音频声道都在手机端——社区那套"不卡"配置大半是手机侧 Car+ 的功劳。
- **瓶颈在手机端编码 / 无线链路，车机端参数边际收益很低。**

### 最终回退动作（用户确认：只撤编码高度，保留 FPS 开关；分辨率默认改 2K）
- 删除：encW/encH 字段、`computeVideoDisplay()`、setScreenSize 调用、buildConfig 的 vw/vh 改造、`PREF_CAST_VIDEO_HEIGHT`；`Settings.castVideoHeight`；主页"跟随/988"toggle；3 个 diauto.xml 的 `cast_vheight_*` 字符串。
- 保留：主页 FPS 30/60 快捷开关（`cast_fps_tabs`，与设置页 castFps 同源）。
- 分辨率默认 1(1080p) → **0(2K)**：`IccoaManager.castResolutionCap()` 与 `Settings.castResolution` 两处默认值同步改（修掉"注释说默认2K、代码却默认1080p"的不一致）。
- 重新编译 `assembleGithubRelease` 通过；dex 反查确认 `computeVideoDisplay`/`cast_video_height`/`cast_vheight` 全部消失、`getInt("cast_resolution2", 0x0)` 落地；签名 CN=miauto-local；`adb install -r` 已覆盖推送车机（versionName 0.2.8）。

**当前车机状态**：分辨率默认 2K、帧率 30/60 开关保留、编码高度已移除。若要根治卡顿，方向应转向手机端（Car+ 的 QP/编码设置）与无线链路（信道/带宽），而非车机端画布参数。
