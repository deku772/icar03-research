# 16 — 车控接口突破：Car API 直写车辆属性（2026-12-02）

## 结论

**自建语音可以替代原厂进行车控。** 通过标准 Android Automotive Car API（`android.car.ICar` → `ICarProperty`），以 root 身份直接读写车辆属性。实测写入 HVAC 温度和风量均生效（回读确认）。

至此整条链路的三段全部闭环：
1. **采集→ASR**：第三方 App 录音 → 火山豆包实时识别 → 文本（见 [15](15-p0-closed-loop-asr-2026-12-02.md)）
2. **文本→意图**：本地命令词解析（待实现，固定句式用规则/槽位即可）
3. **意图→车控**：CarPropertyManager.setProperty()（本文验证）

## 接口发现

### car_service 与 Vehicle HAL

`service list` 输出：

```
4  car_service: [android.car.ICar]
```

`dumpsys car_service` 显示这是完整的 Android Automotive CarService，内含 `CarPropertyService`、`PowerManagementService`、`DrivingState`/`UXR` 管理等。Vehicle HAL 接口为 `android.hardware.automotive.vehicle@2.0::IVehicle`。

`android.car.jar` 位于 BOOTCLASSPATH（实际代码在 `boot-android.car.vdex`，355KB），任何进程可用 `Class.forName("android.car.Car")` 加载。

`ICarProperty.getPropertyList()` 返回 **649 个属性配置**，含标准 HVAC/车门/后视镜/座椅属性和大量厂商私有属性（0x214xxxxx）。

### 权限模型

`android.car.permission.CONTROL_CAR_CLIMATE` 等车控权限均为 `signature|privileged`。普通 App 无法 `pm grant` 获取。

**root (uid 0) 直接绕过权限检查** —— `checkCallingOrSelfPermission` 对 uid 0 返回 GRANTED。实测 app_process 以 su 运行即可读写。

## 实测数据

### 属性读取（getProperty）

| 属性 | Hex | 区域 | 当前值 |
|---|---|---|---|
| HVAC_TEMPERATURE_SET | 0x15600503 | 0 / 0x1000 / 0x2000 | 23.5°C |
| HVAC_FAN_SPEED | 0x15400500 | 0 / 0x1000 / 0x2000 | 0 |
| HVAC_FAN_DIRECTION | 0x15400501 | 0 / 0x1000 / 0x2000 / 0x3000 | 1 / 0 / 0 / 1 |
| HVAC_AUTO_RECIRC_ON | 0x15200512 | 4 区 | false |

### 属性写入（setProperty）— 核心验证

| 操作 | 结果 | 回读 |
|---|---|---|
| 温度 0x15600503 → 24.0 | 调用成功 | **24.0**（原 23.5）✅ |
| 风量 0x15400500 → 3 | 调用成功 | **3**（原 0）✅ |
| 自动内循环 0x15200512 → true | 调用成功 | false（未生效） |
| HVAC_POWER_ON 0x15200510 | getProperty 返回 null | **VHAL 未暴露** |
| HVAC_AC_ON 0x15200505 | getProperty 返回 null | **VHAL 未暴露** |

关键：写入后需 `Thread.sleep(300)` 再回读，VHAL 处理是异步的。首次测试无延迟回读误判为"写入无效"。

### VehiclePropertyIds 常量表（反射枚举）

HVAC 相关：

| 常量 | Hex | 说明 |
|---|---|---|
| HVAC_TEMPERATURE_SET | 0x15600503 | 目标温度 Float 18-32°C |
| HVAC_TEMPERATURE_CURRENT | 0x15600502 | 当前温度（只读） |
| HVAC_FAN_SPEED | 0x15400500 | 风量 Integer 1-7 |
| HVAC_FAN_DIRECTION | 0x15400501 | 吹风模式 |
| HVAC_AC_ON | 0x15200505 | AC 开关（未暴露） |
| HVAC_POWER_ON | 0x15200510 | HVAC 电源（未暴露） |
| HVAC_RECIRC_ON | 0x15200508 | 内循环 |
| HVAC_AUTO_RECIRC_ON | 0x15200512 | 自动内循环 |
| HVAC_DEFROSTER | 0x13200504 | 除霜 |
| HVAC_SEAT_TEMPERATURE | 0x1540050b | 座椅加热 |
| HVAC_SEAT_VENTILATION | 0x15400513 | 座椅通风 |
| HVAC_STEERING_WHEEL_HEAT | 0x1140050d | 方向盘加热 |
| HVAC_DUAL_ON | 0x15200509 | 双温区 |
| HVAC_AUTO_ON | 0x1520050a | 自动模式 |
| HVAC_MAX_AC_ON | 0x15200506 | 最大制冷 |
| HVAC_MAX_DEFROST_ON | 0x15200507 | 最大除霜 |

车身相关：

| 常量 | Hex | 说明 |
|---|---|---|
| DOOR_POS | 0x16400b00 | 车门位置 |
| DOOR_MOVE | 0x16400b01 | 车门移动 |
| DOOR_LOCK | 0x16200b02 | 车门锁 |
| MIRROR_FOLD | 0x11200b45 | 后视镜折叠 |
| MIRROR_LOCK | 0x11200b44 | 后视镜锁 |
| MIRROR_Y/Z_POS/MOVE | 0x14400b4x | 后视镜调节 |
| SEAT_* | 0x15400b8x | 座椅（前后/靠背/头枕/高度） |
| SEAT_BELT_BUCKLED | 0x15200b82 | 安全带 |
| FUEL_DOOR_OPEN | 0x11200308 | 油箱盖 |
| PERF_VEHICLE_SPEED | 0x11600207 | 车速 |
| PERF_ODOMETER | 0x11600204 | 里程 |

厂商私有（0x21400961~0x972 等）用途待逆向。`0x21400961` 当前值 0。

## 遗留问题

1. **AC 开关语义**：`HVAC_AC_ON` / `HVAC_POWER_ON` 未在 VHAL 暴露。可能的替代：
   - 风量=0 当关、风量≥1 当开（已验证风量可写）
   - 厂商私有属性（0x2140096x 系列）可能承载 AC 开关
   - `HVAC_AUTO_RECIRC_ON` 写 true 无效，可能需要 HVAC 激活后才接受
2. **写入时序**：VHAL 异步处理，写后 300ms 内回读可能仍是旧值
3. **非 root 路径**：普通 App 无 CONTROL_CAR_CLIMATE 权限。可选方案：
   - App 通过 `su -c 'CLASSPATH=cartest.dex app_process ... CarControl'` 调 helper dex（已验证可行）
   - 注入 packages.xml 授予权限（需重启 system_server）
   - 装为 priv-app（需写 /system，不推荐）

## 工具与复现

```bash
# 构建
cd tools/cartest
javac -encoding UTF-8 -source 8 -target 8 -bootclasspath ../sdk/android-9/android.jar -d classes CarTest.java
java -jar ../sdk/android-9/lib/d8.jar --release --output . classes/CarTest.class

# 运行（root）
adb push classes.dex /data/local/tmp/cartest.dex
adb shell "/oemdata/xbin/su -c 'CLASSPATH=/data/local/tmp/cartest.dex /system/bin/app_process /system/bin CarTest'"
```

源码：`tools/cartest/CarTest.java`（反射调用，无需编译期依赖 android.car）。

## 对整体方案的影响

1. **车控路线确定**：Car API 直写属性，不需要逆向 supercar/wecarflow 的内部 AIDL
2. **命令词覆盖范围**：温度、风量、吹风模式、座椅加热/通风、除霜、后视镜折叠、门锁——全部有属性支撑
3. **集成点**：voiceassist 的 asr() 拿到文本后，跑一个本地意图解析（固定句式规则匹配），映射到 setProperty 调用
4. **原厂语音可彻底替换**：采集 + ASR + 意图 + 车控全链路自建，不再依赖 wecarflow/mbspeechserver

## 附：voiceassist 集成成果（2026-12-02 晚）

链路：ASR 文本 → `CarControl.handle()` 命中车控 → `CarDaemon`(root, 127.0.0.1:39527) → ICarProperty.setProperty；未命中 → `Chat.answer()`(时间/GPS+逆地理/天气/LLM) → `Tts.synth()` 播报。

**实测属性语义**：FAN_SPEED 0x15400500 仅 area 0 可写；TEMP_SET 0x15600503 **必须三区 0/0x1000/0x2000 同写**（单写 area0 被 VHAL 忽略，这是「调到24度不生效」根因）；fan=0 关空调被拒、HVAC_AC_ON/POWER_ON 未暴露 → 依赖物理按键。

**工程坑**：javac 必须 `-encoding UTF-8`；manifest 权限变更必须 aapt 重打 base.apk；d8 需输入内部类通配；Windows MSYS 需 `MSYS_NO_PATHCONV=1`；`bindProcessToNetwork(usb0)` 会把 ASR 默认路由钉死导致 TLS RST，改用 `Network.openConnection()` 显式 + 系统默认回落。

**工具集**：`tools/voiceassist/` 下 build.sh / push_all.sh / car_install.sh / daemon_install.sh / stock_voice.sh / dump_stock_voice.sh / pull_stock_voice.sh / extract_commands.py。

## 附2：ASR / TTS 通道（2026-12-02 晚）

火山实时 ASR（自研 WebSocket 二进制）在车机上长期 SSL `Connection reset by peer`。新增硅基流动标准 HTTPS 通道：`POST /v1/audio/transcriptions` 上传 16k/16bit/mono WAV（raw PCM + 44 字节 RIFF 头，multipart form-data），`model=FunAudioLLM/SenseVoiceSmall`，响应 `{"text":...}`（含 emoji，需清洗）；`POST /v1/audio/speech` `model=FunAudioLLM/CosyVoice2-0.5B`、`voice=FunAudioLLM/CosyVoice2-0.5B:alex`（必须带模型前缀）返回二进制 mp3。ASR/TTS 共用一个 Key，逐 INTERNET 网络显式 openConnection 选路，不 bindProcessToNetwork。硅基流动 402/code=30001 为单账号余额不足（免费模型需实名认证），代码自动回落火山 ASR 与兜底提示音。
