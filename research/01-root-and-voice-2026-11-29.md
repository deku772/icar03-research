# iCAR03 车机 Root 与语音系统技术研究

> 归档日期：2026-11-29
> 目标设备：奇瑞 iCAR 03 车机（10.50.249.197:5555）
> 研究范围：投屏绿条修复、车机 Root 可行性、语音唤醒机制、自研轻量语音替代方案
> 所有结论均基于实机 ADB 探测、内核配置解析、APK 反编译与公开威胁情报

> **状态更新（2026-11-29 晚）**：本文 §4 的 Root 可行性分析（CVE 路线）未采用。
> 实际 root 已通过厂商 `/vendor/bin/mount_nfs.sh` 中的免认证 root telnetd 获得，
> 见 [08 — Root 已获取](08-root-obtained-vendor-telnetd-2026-11-29.md)。
> 语音包停用也已实测完成（`pm disable-user`，释放 ~392MB），见 08 §10。

---

## 0. 设备基线（实机实测）

| 项 | 值 |
|---|---|
| ADB | `10.50.249.197:5555`（`ro.adb.secure=0`，无 RSA 认证） |
| 平台 | Qualcomm SA8155 / `msmnile_gvmq`，运行于 QNX Hypervisor guest VM |
| ABI | `arm64-v8a, armeabi-v7a, armeabi` |
| Android | 9（API 28） |
| 内核 | `4.14.156-perf #4 SMP PREEMPT Mon Nov 10 10:28:36 CST 2025 aarch64`（yue@ThinkPad-neo-14 编译） |
| SPL | `2021-10-05` |
| adb shell UID | `uid=2000(shell)`，无 `su` |
| `adb root` | `adbd cannot run as root in production builds` |
| `ro.debuggable` / `ro.secure` | `0` / `1` |
| `ro.boot.flash.locked` / `verifiedbootstate` | 空 |
| SELinux | **Permissive**（`getenforce`） |
| Seccomp | `0`（未启用） |
| kptr_restrict | `2`（`/proc/kallsyms` 地址全 0） |
| `/proc/config.gz` | **存在**，33KB，已解压存档 5640 行 |
| 分区 | virtio_blk（vda…vdk）；`/dev/root`=system 5.8G（96% 占用）、`dm-0`=/vendor ext4 ro、`vdd`=/mnt/vendor/persist 27M |
| 裸块节点 | guest 内无 `by-name`、无 boot/system 裸节点 |

**存储位置**：`root-backup/2026-11-29/`（625M 备份，见 §4.1）

---

## 1. 投屏绿条问题（已修复并交付）

### 1.1 现象

MiAuto 投屏页切回原车桌面、或切到其他 APP 再回来，屏幕顶部出现约一根手指宽的青绿色条带覆盖投屏；时间久了覆盖整个桌面。

### 1.2 根因（逐像素实证）

截图 `now-1129.png` 用标准库 zlib+struct 解码 PNG RGBA：

| y 坐标 | RGB |
|---|---|
| 0–71 | `(0,150,136)` = `#009688`，全宽纯色 |
| 72+ | 正常桌面内容 |

- 72px 精确对应 `StatusBarWindowView` 的 `activeBuffer=[1920x72,RGBA_8888]`，`ty=DISPLAY_OVERLAY`，uid=10017（`com.android.systemui`）。
- `#009688` = MiAuto `res/values/colors.xml` 的 `brand_teal`，被 `AppTheme` 设为 `colorPrimary` / `colorAccent`。
- 另有 `StatusContentWindowView`，`fillxfill` + `DISPLAY_OVERLAY` → 对应"久了覆盖整个桌面"。
- `IcocaProjectionActivity` 主题 = `@style/AppTheme`（Manifest:205），**未**调用 `SystemUI.apply()`（全局仅 MainActivity / SettingsActivity 调用），只在 `hideSystemUi()` 设 `systemUiVisibility`。
- `AppTheme` 未声明 `android:statusBarColor`，Android 9 从 `colorPrimary` 派生 → teal。iCAR03 状态栏是 `DISPLAY_OVERLAY`，z 序高于普通应用窗口，`FLAG_FULLSCREEN` 压不住；切页时 SystemUI 按 top window 的 `statusBarColor` 重绘 72px bar → 绿条。

### 1.3 修复（v0.2.9.5 / versionCode 50）

| 文件 | 改动 |
|---|---|
| `app/src/main/res/values/styles.xml` | 新增 `ProjectionTheme`（parent=AppTheme），`android:statusBarColor` / `navigationBarColor` = `@android:color/transparent`，`windowDrawsSystemBarBackgrounds=true` |
| `app/src/main/AndroidManifest.xml` | `IcocaProjectionActivity` theme 改为 `@style/ProjectionTheme` |
| `IcocaProjectionActivity.kt` | `hideSystemUi()` 显式 `FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS` + 透明 system bar；新增 `restoreSystemBarColors()`，在 `onStop` / `onDestroy` 恢复 `da_background` |
| `CHANGELOG.md` / `README.md` / `README.zh-CN.md` | 同步 0.2.9.5 |

- Git commit `2d7bf17` 已推到 `deku`（gitee.com/deku772/MiAuto.git）。`origin`（guo-zhc）返回 403 Access denied，未改动 origin 配置。
- APK：`MiAuto/source/app/build/outputs/apk/github/release/com.miauto.app_0.2.9.5.apk`（9,895,642 字节，编译 10m5s），`adb install -r` → Success。
- 构建日志：`miauto-build-0.2.9.5.log`

---

## 2. 语音系统架构（反编译 + 实机）

### 2.1 进程拓扑与内存

| 进程 | UID | ABI | PSS / Native Heap |
|---|---|---|---|
| `com.tencent.supercar:speechserver` (pid 2601) | u0_a26 (10026) | **armeabi-v7a（32 位）** | **413,938 KB / 289,640 KB** |
| `com.mengbo.speechagent` | 1000 | arm64 | ~14.5 MB |
| `com.mengbo.speechagent:daemon` | 1000 | arm64 | ~9.2 MB |
| `com.mengbo.mbspeechserver` | 1000 | arm64 | ~6.3 MB |
| `com.tencent.wecarflow` / `wecarflow:coreService` / `wecarflow:intraspeechserver` | u0_a31 | — | — |

- 语音服务链：`com.mengbo.mbspeechserver`（PERS）持有到 `com.tencent.supercar/.speechserver.service.WecarService` 的绑定；`mbspeechserver` 的 `MBSpeechService` / `SawSayService` 被 launcher:acsetting、adasvisualizer、huaweihicar、carsettings 绑定。
- `com.tencent.supercar` Manifest 有 **`android:persistent="true"`** → system_server 守护。

### 2.2 "定时杀死语音 / 按键才拉起"不可行（实证）

1. `am force-stop com.tencent.supercar` 后 3 秒，PID 仍为 2601，进程未被杀死。
2. `SuperCarEngine.init()` → `initAISDK()` 开头无条件 `preloadEngineData()`，判断条件仅 `mDataLoaded=false`，**与 `wakeupModuleEnable` 无关**；`service/b.smali` 的 `mSecondaryInitAfterPrepareTask` 亦调用一次。
3. `preloadEngineData()` 调 `DingdangInterfaceV2.create(0, DATA_PATH)`，flags = `FLAG_VOICE_SEMANTIC_ONLINE | FLAG_VOICE_SEMANTIC_OFFLINE | FLAG_WAKEUP_CUSTOM`，一次性加载全部模型 → 289MB Native Heap 是开机常驻成本。
4. 即使能杀死，按键拉起时照样全量 preload，内存无改善。
5. 关热词（`wakeupModuleEnable=false`）只省 `mdl_wakeup_custom` 14.7MB，大头在 `mdl_vts` 136M + `tts_model` 62M + `mdl_vtt` 23M。

### 2.3 语音配置体系

- APK：`/system/priv-app/MB_DingDang/MB_DingDang.apk`（381MB）、`/system/app/MB_MBSpeechAgent/MB_MBSpeechAgent.apk`（23MB）
- `ConfigManager` 优先读 `/sdcard/tencent/wecarspeech/cfg/<filename>`，不存在才读 APK assets。
- `assets/comm.cfg` 关键字段：
  - `wakeupModuleEnable: true`、`oneShotDisabled: false`、`zeroShotDisabled: true`
  - `channelNumber: 6`、`micNumber: 4`、`audioSource: 1`、`halAdapter: pal`
  - `aisdkFullVersion: dingdangsdk-android-wecar_assistant_wk_regular_multi-r-3.0.1.241122.1271-armeabi-v7a-SNAPSHOT`
  - `aisdkDataName: resource-qirui_iCar_S56_zhongwen_gaopei-r-3.0.1.241122.1271-SNAPSHOT`
- `SpeechSettings.isWakeupModuleIntegrated()` / `setOneShotEnabled()` / `setZeroShotEnabled()` 均读 `wakeupModuleEnable`；设 false 时日志写「不支持唤醒模块」，热词引擎不启动。
- 设置 key 不在 Android Settings 中（`settings get` 全 null）：`speech_setting_key_voice_wake_up`、`speech_setting_key_oneshot`、`speech_setting_key_zeroshot`、`speech_setting_free_wake_up`、`aisdk_freewakeup_switch`
- 模型目录 239M：`/sdcard/tencent/wecarspeech/data_duplex/`，`EnvironmentUtils.getDingDangFullPath()` 基于 `Environment.getExternalStorageDirectory()`
- 版本文件：`data.version` = `resource-qirui_iCar_S56_zhongwen_gaopei-r-3.0.1.241122.1271-SNAPSHOT`；`check_version.json` 声明 library `android-beta-2.2.0.210416.1` / nlp `4.0.0.20210315120403`；`md5.log` 含全文件 MD5。
- 反编译产物：`voice-research/agent_smali`、`ding_smali`，配置样本 `cfg/assets/*.cfg`

### 2.4 按键唤醒链路（自研集成关键）

- 方向盘按键 → `com.mengbo.speechagent/vcsdk/hardkey/HardKeySupport.sendButtonPressBroadcast(Int)` → `sendBroadcast(Intent("VOICE_BUTTON_FROM_SPEECH_AGENT_ACTION").putExtra("pressType", value))`
- **该广播是隐式广播**（无 `setPackage` / `setComponent`）→ MiAuto 可注册 receiver 接收
- MiAuto 现状：`RECORD_AUDIO granted=true`、`targetSdk=36`、支持 arm64-v8a
- 音频策略：`Built-In Mic` / `Built-In Back Mic` 等；原车 SDK 用 6 通道/4 mic 阵列做 AEC，普通 app 只能拿单声道

### 2.5 模型更新可行性

- 模型是腾讯 dingdang SDK 私有格式（`model.pt` / `.cfst` / `.ova` / `.trf`），必须与 32 位 armeabi-v7a native so 版本匹配
- `check_version.json` + `md5.log` 双重校验；换文件须同步更新，否则不加载
- 三条路线：
  1. 官方 OTA：`com.mengbo.fota` 推新版本资源包（最稳）
  2. 无 root 配置覆盖：写 `/sdcard/tencent/wecarspeech/cfg/comm.cfg` 关热词（可回滚，省 14.7M）
  3. 手动裁剪/替换：需同版本 SDK 定制资源包 + 重算 MD5（功能降级，不提升识别率）

---

## 3. 自研轻量语音替代方案（2026 开源栈）

### 3.1 结论

**可行，且更省内存。** 不 root 也能做原型：接隐式按键广播 + `AudioRecord(VOICE_RECOGNITION)` + 本地 ONNX 推理。Root 成功后仅需 `pm disable` 原 APK 即可切换。

### 3.2 推荐技术栈

| 组件 | 选型 | 许可证 | 体积 |
|---|---|---|---|
| 框架 | sherpa-onnx 2.0.1 / 1.12.33（2026-03） | Apache-2.0 | 官方 AAR 44–47MB，arm64-v8a，无需 NDK 构建 |
| 流式 ASR | Zipformer int8 中文 | Apache-2.0 | 小模型 ~30MB / 大模型 168MB |
| 离线二次解码（可选） | Paraformer small int8 | Apache-2.0 | 78MB |
| VAD | Silero VAD int8 | MIT | 208KB |
| 唤醒词 KWS | 3M 参数 zh-en transducer | Apache-2.0 | 小模型 |
| TTS | Piper / Matcha / Kokoro / VITS | 各模型协议 | <100MB |

- 支持 QNN（高通 NPU）后端，但 QNX guest 下未必可用，先用 CPU。
- 参考实现：`github.com/JackLiKa/android-dsh` 的 `docs/sherpa-offline-speech.md`（完整 Kotlin 路径、SHA-256 校验、踩坑记录）。工作区无此仓库。

### 3.3 内存对比

| 方案 | 常驻内存 |
|---|---|
| 原车 speechserver | 289MB Native Heap，开机常驻 |
| sherpa 流式模型常驻（关二次解码/标点） | Native Heap PSS ~216MB，应用总 PSS ~315MB |
| sherpa 小模型 + **按键触发才加载、用完释放** | 30–60MB，平时 0 占用 |

### 3.4 工程要点

- `androidResources { noCompress += listOf("onnx", "txt") }`：`AAsset_getBuffer` 要求资产以 Stored 方式入包，不能压缩
- `AudioRecord(VOICE_RECOGNITION)`，16kHz mono PCM16，`NoiseSuppressor` + `AutomaticGainControl`，每 100ms（1600 采样）送一次
- `FeatureConfig(sampleRate=16000, featureDim=80, dither=0)`；`OnlineModelConfig(..., modelingUnit="cjkchar")`；`decodingMethod="modified_beam_search"`、`maxActivePaths=4`
- 热词受 2002 token 词表限制，含未登录字的整行会被跳过 → 加载时按 `tokens.txt` 过滤
- VAD 静音端点：minSilence 0.45s / minSpeech 0.25s
- 车机 6 通道/4 mic 阵列带 AEC；普通 app 单声道 → 嘈杂环境识别率下降，需软件降噪补偿
- TTS 可用 AudioTrack 直接播，不经过原车 SawSayService
- 空调/导航语义联动需自行对接 CAN 或走 AIDL

### 3.5 实施路线

1. **无 root 原型**：MiAuto 接 `VOICE_BUTTON_FROM_SPEECH_AGENT_ACTION` 隐式广播 + 集成 sherpa-onnx 小模型 → 验证识别率与内存
2. **Root 线并行**：按 CVE-2023-21255 准备提权
3. **切换**：root 成功后 `pm disable` 原语音包，释放 289MB

---

## 4. Root 可行性研究

### 4.1 强制备份（用户硬性要求，已完成）

`root-backup/2026-11-29/`，625M：

| 内容 | 说明 |
|---|---|
| `props/getprop.txt` | 全量属性 |
| `props/settings_global.txt` / `settings_secure.txt` | 系统设置快照 |
| `system_info/` | config.txt（5640 行）、mounts、partitions、uname、kallsyms 过滤、config.gz 原始 |
| `speech_cfg/data_duplex/` | 249MB，159 个语音模型/配置文件 |
| `apk/` | MB_DingDang.apk 381MB、MB_MBSpeechAgent.apk 23MB |

**限制**：QNX Hypervisor guest 内无 boot/system 裸块设备节点，`by-name` 不存在，dd 不出 boot.img。完整备份 boot/initramfs/system/vendor/persist 需 root 后从 QNX 侧或 fastboot/EDL 做，且须先验证恢复路径。

### 4.2 内核配置解析（`/proc/config.gz`）

```bash
# 正确做法：设备端解压后再重定向，直接 cat 会损坏二进制
adb shell "gzip -dc /proc/config.gz" > config.txt
```

**保留（利于利用）**：

```
CONFIG_NAMESPACES=y
CONFIG_NET_NS=y
CONFIG_COMPAT=y
CONFIG_NETFILTER=y / CONFIG_NF_CONNTRACK=y / CONFIG_NF_NAT=y
CONFIG_SLUB=y / CONFIG_SLUB_DEBUG=y / CONFIG_SLUB_CPU_PARTIAL=y
CONFIG_KALLSYMS=y / CONFIG_KALLSYMS_ALL=y
CONFIG_BPF=y / CONFIG_BPF_SYSCALL=y
CONFIG_DEBUG_FS=y
CONFIG_MODULES=y / CONFIG_MODULE_UNLOAD=y
CONFIG_SECCOMP=y
CONFIG_SECURITY_SELINUX=y / CONFIG_SECURITY_SELINUX_DEVELOP=y
CONFIG_ANDROID_BINDER_IPC=y
CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"
```

**关闭（关键排除项）**：

```
# CONFIG_USER_NS is not set          ← 排除所有依赖 userns 的 exp
# CONFIG_PID_NS is not set
# CONFIG_UTS_NS is not set
# CONFIG_DEVMEM is not set
# CONFIG_PROC_KCORE is not set
# CONFIG_KPROBES is not set
# CONFIG_USERFAULTFD is not set
# CONFIG_POSIX_MQUEUE is not set
# CONFIG_HARDENED_BRANCH_PREDICTOR is not set
```

**加固项（增加难度）**：`SLAB_FREELIST_RANDOM=y`、`SLAB_FREELIST_HARDENED=y`、`HARDENED_USERCOPY=y`、`ARM64_PAN=y`、`ARM64_UAO=y`、`ARM64_VA_BITS_39=y`、`UNMAP_KERNEL_AT_EL0=y`

**其他实证**：`/sys/kernel/debug/binder/` 下 state/stats/transactions/proc 可读（binder 调试接口开着）；`/system` 只读（touch 失败）。

### 4.3 漏洞评估矩阵

| CVE | 结论 | 依据 |
|---|---|---|
| CVE-2019-2215（binder UAF） | **排除** | 2019-10-01 已修，本机 SPL 2021-10 |
| CVE-2020-0041（binder UAF） | **排除** | 2020-03 已修，且只影响含 2019-02 binder refactor 的 Android 10 分支 |
| CVE-2021-22555（netfilter 2 字节溢出） | **排除** | **需 `CONFIG_USER_NS`，本机 not set**（此前 `max_user_namespaces=27524` 是误判，仅 sysctl 默认值） |
| BadSpin / CVE-2022-20421 | **排除** | 公开 exp 仅支持 5.4/5.10，不适用 4.14 |
| **CVE-2023-21255（binder UAF）** | **首选，命中** | 4.14 分支 ASB-2023-07-05 backport（Linux 4.14.319/4.14.320），本机 4.14.156 未修；无公开一键 exp，需自行移植 ARM64 4.14；Google OffensiveCon 2024 有完整 chain（leak → unlink → arbitrary read → root） |
| CVE-2024-26926（binder offset alignment，CVSS 8.5） | 备选 | 4.14 是否 backport 待查；不依赖 userns，可通过 `ioctl(BINDER_WRITE_READ)` 直接触发 |
| CVE-2024-56556（binder freeze UAF） | 备选 | 2025-04-05 修，本机 4.14.156 大概率命中，但涉及 freeze 特性，4.14 可能不存在 |
| EDL 9008 / QNX 侧 | 最后手段 | 需拆机 + 签名固件 |

### 4.4 有利条件与落地注意事项

- **SELinux Permissive + Seccomp 0 + NoNewPrivs 0** → 提权后不会被 SELinux 拦，难度大幅下降
- `KALLSYMS_ALL=y` + `DEBUG_FS=y` + binder debugfs 可读 → 信息泄露面充足
- 加固项（freelist hardened / HARDENED_USERCOPY / PAN / UAO）→ 堆利用需精细构造
- QNX Hypervisor guest：提到的是 guest kernel root，可改 Android 系统、禁语音服务；动不了 QNX 侧和整车 CAN 域
- 临时 root 重启失效；持久化需 Magisk patch boot.img → fastboot flash（需 bootloader 可写）或开机自启 app 重跑 exploit
- 提权后验证三连：`id`（uid=0）、`setenforce 0; getenforce`（Permissive）、`mount -o rw,remount /system`（成功则可改系统）
- 改系统前务必补做 boot/system/vendor/persist 全分区备份并验证恢复路径

---

## 5. 证据与产物索引

> 下列为本地工作目录的相对路径，仅作来源说明；镜像、APK、反编译产物均不入库。

| 类型 | 路径 |
|---|---|
| 车机截图 | `now-1129.png` |
| 内核配置 | `root-backup/2026-11-29/system_info/config.txt` |
| 完整备份 | `root-backup/2026-11-29/`（625M） |
| 语音反编译 | `voice-research/agent_smali`、`ding_smali`、`cfg/assets/*.cfg` |
| 语音 APK | `voice-research/MB_MBSpeechAgent.apk`、`MB_DingDang.apk` |
| 修复 APK | `MiAuto/source/app/build/outputs/apk/github/release/com.miauto.app_0.2.9.5.apk` |
| 构建日志 | `miauto-build-0.2.9.5.log` |
| MiAuto 仓库 | `MiAuto/source`（commit `2d7bf17` → deku） |
| 工作记忆 | 本地留存，不入库 |

---

## 6. 常用命令速查

```bash
ADB="adb"; D="10.50.249.197:5555"
$ADB connect $D

# 内核与提权条件
$ADB -s $D shell "gzip -dc /proc/config.gz" > config.txt
$ADB -s $D shell getenforce
$ADB -s $D shell "cat /proc/self/status | grep -iE 'Seccomp|CapEff|NoNewPrivs'"
$ADB -s $D shell "ls /sys/kernel/debug/binder/"

# 语音进程与内存
$ADB -s $D shell ps -A | grep -iE "speech|voice|wecar"
$ADB -s $D shell dumpsys meminfo com.tencent.supercar:speechserver
$ADB -s $D shell "dumpsys activity processes | grep -i -A5 speechserver"

# 语音配置
$ADB -s $D shell "ls /sdcard/tencent/wecarspeech/cfg/"
$ADB -s $D shell "cat /sdcard/tencent/wecarspeech/data_duplex/data.version"

# 绿条取证
$ADB -s $D shell dumpsys SurfaceFlinger | grep -A8 StatusBarWindowView
$ADB -s $D shell screencap -p /sdcard/now.png && $ADB -s $D pull /sdcard/now.png .
```

---

## 7. 后续行动建议

1. **立即可做（无 root）**：MiAuto 接按键广播 + sherpa-onnx 小模型原型，验证识别率与内存；写 `/sdcard/tencent/wecarspeech/cfg/comm.cfg` 关热词（可回滚）。
2. **Root 准备**：基于 CVE-2023-21255 移植 ARM64 4.14 利用链；同时补做全分区备份并验证恢复路径。
3. **切换条件**：root 成功后 `pm disable` 原语音包，释放 289MB Native Heap。

> 任何 root 动作前：先备份、先验证恢复路径、先确认不影响倒车影像/空调联动等整车功能。
