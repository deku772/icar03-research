# 12 — 参考项目 home-mate（小瑞）的端侧语音架构

> 2026-11-30。静态阅读 [yes999zc/home-mate](https://github.com/yes999zc/home-mate) 三仓（`home-mate` / `home-mate-gateway-android` / `home-mate-gateway-linux`），未在本车实机验证。
> 关联：[11 — 自建语音助手方案与云端链路复核](11-voice-rebuild-2026-11-30/README.md)

## 1. 它是什么

「小瑞 · rui」的纯 Rust 重写版：边缘大脑 `hm-core` + Vue 3 控制台（`:8930`）+ 多形态网关（Echo Dot 2 / 小米 LX06 / Android APK）+ 北向协议 v2。最贴我们场景的是 **`home-mate-gateway-android`**：零依赖 APK，**Android 5.0（API 21）–16**，iCAR 03 的 Android 9 可直接跑。

| 仓库 | 作用 | 协议 |
|---|---|---|
| `yes999zc/home-mate` | `hm-core` 边缘大脑 + 控制台 + 北向 v2 协议 | AGPL-3.0（协议规范 Apache-2.0） |
| `yes999zc/home-mate-gateway-android` | Android 通用网关 APK，含离线 KWS | AGPL-3.0 |
| `yes999zc/home-mate-gateway-linux` | 音箱本体（Dot2 / LX06）方案 | AGPL-3.0 |

## 2. 与我们 [11](11-voice-rebuild-2026-11-30/README.md) 的对照

| 环节 | home-mate 做法 | 对我们的意义 |
|---|---|---|
| 唤醒 | 端侧 Sherpa-ONNX **JNI** + WenetSpeech Zipformer int8 KWS，随 APK 打包 | 与我们选型同路，确认 8155 可行；KWS 与 ASR 引擎解耦 |
| VAD | Silero VAD v4，模型 **643,854 B**，SHA-256 锁定 | 固定体积，可直接进 `/data` |
| 回声消除 | 播中**软件 PBFDAF AEC** 打断，不依赖硬件 AEC | 车内原车有 DSP AEC；只有自建要"播报中打断"才需要它 |
| ASR | **云端**，OpenAI 兼容 `/v1/audio/transcriptions`，`FunAudioLLM/SenseVoiceSmall` | **直接反驳 11 号文档"ASR 端侧"的取舍**：人家在 256MB 音箱上都把 ASR 放云 |
| TTS | **云端**，火山 `seed-tts-2.0`，或任意 `/v1/audio/speech` | 与"TTS 云合成"决策一致 |
| 唤醒切片 | `wake_dur_ms` 精准切片 + **1.6s pre-onset ring buffer** | 解决"唤醒词首字被吃掉"，P0 录音必须照做 |
| 灵敏度 | 分硬件家族独立：Dot2 `0.32/2.50`、LX06 `0.20/2.50`、Android `0.22/3.00` | 我们的起点值；车内有路噪+音乐，必须重标定 |
| 对话 | 默认**半双工**；9 秒免唤醒追问窗口；本地退出词毫秒级打断；全双工标"开发中" | 与车内场景天然吻合，不为全双工买单 |
| 体积 | `full-arm64` ~13MB（含 JNI + KWS 模型）/ `universal` ~21MB / `slim` ~225KB | 我们的 APK 体量可直接对标 |

## 3. 值得抄的设计（不看代码也能用）

1. **三个维度分开建模**，不要一个"全双工"布尔值：
   - 音频双工能力（播放中能否持续处理输入）
   - 对话参与状态（本次会话是否开启、怎么唤醒/退出）
   - 主动发言策略（能否未经提问主动播报）

   车内对应：导航播报属"主动发言"，语音助手对话属"参与状态"，音乐播放中打断属"双工能力"。三者混用必出 bug。
2. **设置合同化**：每个可调参数声明所有者、范围、类型、是否允许语音修改、临时/持久、生效时机、实际生效值。P3 做"换音色/调灵敏度"时照这个表设计，避免每个参数写一套关键词分支。
3. **诊断与修复分离**：先说观测到哪一段、哪段异常、哪段未知，不把"查询状态"升级成"重启服务"。
4. **降级必须可见**：参考失效/断线时不允许继续报"全双工正常"。

## 4. 不能直接抄的

- **AGPL-3.0**：代码级复用（含 JNI 封装、PBFDAF 实现）会把我们的 App 也变成 AGPL，必须开源。只借鉴架构、参数、协议设计不构成衍生。
- 它的"网关 + 核心分离 + 北向 v2 + UDP 8933 发现"是为多房间准备的重型控制面，单车单机不需要，照搬只增加故障面。
- 唤醒应答音、TTS 音色是家用场景调校，80km/h 噪声下要重做幅度/时长/尾音桥接。

## 5. 对我们的直接修正

| 原判断（11 号文档） | 参考后调整 |
|---|---|
| ASR 走端侧 SenseVoice-Small | 若车机联网稳定，**ASR 放云更省**（8155 不必背 228MB 模型和推理负载）；端侧只保留 KWS + VAD + 切片。离线兜底再留端侧小模型 |
| TTS 云合成 | 不变，且可换火山 `seed-tts-2.0` 或 CosyVoice2 |
| 端到端 ≤2.5s | 云端 ASR 要多算一段上行 RTT；若走蜂窝（见 [13](13-cellular-apn-borrowing-2026-11-30.md)），RTT 波动必须进预算 |
| 唤醒用 KWS 阈值待定 | 起点用 Android 家族 `0.22/3.00`，车内重新标定 |
