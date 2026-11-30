# 02 — 音频通路判定树

整个项目只有这一个真风险：**第三方 App 能不能拿到非静音的麦克风 PCM**。
其余（模型、延迟、保活）都是工程量问题，这个是可行性问题。所以 P0 只做这一件事。

## 判定顺序

```
① /vendor/etc/audio_policy_configuration.xml
   ├─ 有 <input> profile 且 attachedDevices 含 builtin_mic
   │    └─ ② 看 VOICE_RECOGNITION 映射到哪个 input
   │         ├─ 映射到独立 input（通常挂 ECNS/beamforming 输出）
   │         │    └─ 结局 A：第三方可采，且有回声消除 → 直接上 L2
   │         └─ 映射到与 MIC 同一个 input（裸 mic）
   │              └─ 结局 B：可采，但无 AEC → 需自建 AEC3 才能常驻
   └─ 无 input profile / 麦克风不在 AP 侧
        └─ 结局 C：麦克风在 QNX/DSP 侧 → 只能 root 直采或半双工
```

## 三条结局对应的工程方案

| 结局 | 采集方式 | AEC | 交互能力 | 工作量 |
|---|---|---|---|---|
| A | `AudioRecord(VOICE_RECOGNITION)` | 硬件 | 可打断，全天候 | 最小 |
| B | `AudioRecord(MIC)` + WebRTC AEC3 | 软件 | 可打断，单核 +8~15% | 中，要调参考信号对齐 |
| C | root + `tinycap` 抓 `/dev/snd/pcmC*D*c`，或抓 speechserver 的共享内存环 | 取决于抓到的是哪一级 | 半双工起步 | 大，且不稳定 |

## 验证命令（按顺序执行，全部只读）

```bash
# 1. 策略文件 —— 最高价值，直接给出 input 清单
adb shell cat /vendor/etc/audio_policy_configuration.xml
adb shell ls /vendor/etc/ | grep -i audio

# 2. 实际存在的声卡与 PCM 节点
adb shell cat /proc/asound/cards
adb shell cat /proc/asound/pcm
adb shell "ls -l /dev/snd/"

# 3. 当前谁在采（停用语音包后应该没有常驻 input client）
adb shell "dumpsys media.audio_flinger | sed -n '/Input thread/,/Output thread/p'"
adb shell dumpsys audio | grep -iE "input|record|source"

# 4. 原语音包用什么 source（反编译后补充，静态证据）
#    lib*.so 里 strings 搜：/dev/snd、hw:0,、AUDIO_SOURCE、VOICE_RECOGNITION

# 5. 按键广播（停用后按方向盘语音键，看还发不发）
adb logcat -c && adb logcat | grep -iE "VOICE_BUTTON|speech_agent|KeyEvent"
```

## 结论落表（P0 填完）

| 项 | 结果 |
|---|---|
| 结局（A/B/C） | |
| 采样率 / 声道 / 位深 | |
| 是否自带 AEC / NS | |
| 第三方可否直接采 | |
| 按键广播是否存活 | |
| 决定采用的方案 | |

## 已排除的可能

- **不能靠"停用语音包"来释放麦克风** —— 停用只影响 APK，不影响 HAL 路由。HAL 侧有没有独立 input，与 APK 死活无关。
- **不能靠 `AudioRecord` 的 `read()` 返回值判断成功** —— 静音流一样返回正数。必须落 wav 人耳听，或用 `sox stat` 看 RMS/峰值。
- **不要先改 audio_policy 试** —— 无写回通路，改坏了整机无声且难恢复。先只读，确认结局 C 才评估是否值得动。
