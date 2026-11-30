# 03 — 延迟预算与打点

目标是"按键松手到听见第一个字" ≤2.5s，常驻唤醒时"唤醒到听见回应" ≤2.0s。

## 预算表

| 环节 | 预算 | 优化手段 | 实测值（P2 填） |
|---|---|---|---|
| 按键 → 开始录音 | 30ms | 广播收到即开 mic，不等 UI | |
| 录音结束 → VAD 判定 | 300ms | 尾静音 300ms，可降到 200ms | |
| 推理前处理（重采样/特征） | 20ms | 直采 16k，避免重采样 | |
| ASR | 900ms | 4 线程 int8；句长 >12 字才分段 | |
| 意图 / LLM | 600ms | 本地规则命中则 <50ms | |
| TTS 首包 | 700ms | 短句优先合成；按标点切段流水线 | |
| 播放起播 | 40ms | `AudioTrack` 低延迟模式，buffer 40ms | |
| **合计** | **2.6s** | | |

## 打点实现

统一用 `SystemClock.elapsedRealtimeNanos()`，不要用 `System.currentTimeMillis()`（会被 NTP 跳变影响）。

```java
long t0 = SystemClock.elapsedRealtimeNanos();   // 按键广播收到
long t1 = ...;                                   // AudioRecord.startRecording 返回
long t2 = ...;                                   // 最后一帧写入
long t3 = ...;                                   // ASR result 回来
long t4 = ...;                                   // 意图结果
long t5 = ...;                                   // TTS 第一帧 PCM 就绪
long t6 = ...;                                   // AudioTrack 首帧播完回调
```

每个点同时写 logcat 和 `/data/local/voice/latency.csv`，跑 100 次出 p50 / p95。**只看 p95**，p50 没有意义。

## 优化优先级（按收益/成本比）

1. **TTS 首包** —— 收益最大。按标点切句，第一段 ≤15 字先合成先播，后面边播边合成。这一步能把感知延迟从 2.6s 压到 1.5s 左右。
2. **LLM 换本地规则** —— 车控固定句式（开空调/调温度/放歌）直接正则+槽位，命中就跳过网络，省 500ms。
3. **VAD 尾静音 300→200ms** —— 省 100ms，代价是句尾稍快被切断，试听确认。
4. **ASR 线程 2→4** —— 先测 2 线程是否已经够；4 线程会和导航抢核。
5. **录音 buffer 缩小** —— 从 20ms 帧降到 10ms，收益小，只在前面都榨干了再做。

## 反面清单

- 不要在 UI 线程做任何模型调用，sherpa-onnx 是同步阻塞的。
- 不要在 `onCreate` 里加载模型 —— 8155 上 SenseVoice 冷加载 1.5~3s，会让首帧卡住。用独立线程预加载，或懒加载 + 首次提示音。
- 不要用 `Handler.postDelayed` 轮询做超时 —— 事件驱动，失败退避重试（这条你在 hotspot 项目里已经踩过了）。
- 不要一次性把整段 PCM 转 float 再喂 —— 边录边转，减少一次全量拷贝。
