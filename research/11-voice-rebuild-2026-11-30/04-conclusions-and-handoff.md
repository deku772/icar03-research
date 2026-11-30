# 04 — 技术结论与交接文档

> 生成时间：2026-11-30
> 用途：给接手 AI / 协作者的完整上下文。本文档自包含，不需要先读其他文档即可理解结论。
> 证据等级标注：【实测】= 有 PC/车机实机数据；【静态】= 从文件/包名/配置推断；【推断】= 逻辑推演，待验证。
>
> **2026-11-30 实机复核修正：** 蜂窝由 Neoway 模块通过 `usb0` 提供，模块同时激活 `CMIOT` 与车企定制 `CMIOTQRSYC.AH` 两个 APN；现役语音主包是 `com.tencent.wecarflow 3.2.1.174`，不是已禁用的 supercar；原车带本地 Larklite/BTTS + 在线 TTS。完整证据与未闭环项见 `docs/05-network-and-cloud-path.md`，与本文旧描述冲突时以 05 为准。

---

## 1. 项目目标

替代 iCAR 03 原车语音栈 `com.tencent.supercar`，自建一套轻量、可改命令词、端到端 ≤2.5s、最终支持常驻唤醒的语音助手。

原车栈已被 `pm disable-user` 停用（PSS 453MB → 62MB，`enabled=3` 跨重启保留）。

---

## 2. 设备与环境基线

| 项 | 值 | 证据等级 |
|---|---|---|
| 车型 / 车机型号 | iCAR 03 / S56_HQX | 【静态】 |
| SoC | SA8155（4×A76 + 4×A55，约骁龙 855 车规版） | 【静态】 |
| 系统 | Android 9 / API 28，kernel 4.14.156-perf | 【实测】 |
| 虚拟化 | QNX Hypervisor guest，virtio_blk | 【实测】 |
| SELinux | Permissive（等于无策略限制），Seccomp 0 | 【实测】 |
| Root | 已获得：`/vendor/bin/mount_nfs.sh` 起免认证 telnetd，`/oemdata/xbin/su` 桥接；`uid=0`，`CapEff=0x3fffffffff` | 【实测】 |
| 恢复能力 | 整卷备份有，**无写回通路** → 改分区 = 只能走 QNX 宿主 / EDL | 【静态】 |
| 音频硬件 | 4 麦阵列（用户描述"4 个五端口"） | 【推断，待 P0 验证】 |
| GMS | 无，Google 语音能力全不可用 | 【静态】 |
| ABI | 单 arm64-v8a | 【静态】 |
| NPU | **不可用**。NNAPI 驱动太旧，ORT QNN EP 不现实，全部 CPU + XNNPACK + int8 | 【静态】 |

### Root 能力边界

能用：

- 直接读 `/vendor/etc`、`/system` 下任意文件（不需要 pull 整个分区）
- `pm grant` 任意运行时权限，`appops set` 任意 AppOp
- 把 APK 放 `/data/app` 并 chown 成任意 uid
- ALSA 层直采：`tinycap` / `tinymix` / `tinypcminfo`（前提 `/dev/snd/*` 可见）
- `cmd deviceidle whitelist`、`am set-standby-bucket` 改保活策略
- 改 `/data` 下任意配置，跨重启保留

不该用：

| 想法 | 后果 | 替代 |
|---|---|---|
| `mount -o rw,remount /system` 塞系统 app | 无写回通路，坏一次拆机 | `/data/app` + root 授权 |
| 改 `/vendor/etc/audio_policy_configuration.xml` | 同上，且可能整机无声 | 先只读分析，确认必要再评估 |
| 刷 Magisk | 无 boot 分区可写，且会破坏 telnetd 后门 | 不需要，root 已经够了 |
| 关更多系统服务 | 车控/仪表联动依赖这些服务 | 只 disable 确认为纯语音的包 |

---

## 3. 核心讨论：为什么原车语音不卡，能不能"复刻路线 + 换更好更轻量的模型"

### 3.1 问题

用户提问：原车语音起码能用、不卡顿，为什么不能复刻它的技术路线，只是把语音模型换成更好、更轻量的？

### 3.2 结论（一句话）

**复刻技术路线的方向正确，但“换更好更轻量模型”打错了靶子——原车不卡靠的是端云分工、独立音频前端和系统级整合，不是简单地“所有重活都在云端”。**

### 3.3 原车不卡的三个原因

| # | 原因 | 证据 / 说明 | 等级 |
|---|---|---|---|
| 1 | **云端 ASR/NLU + 本地/在线混合执行** | 现役主包为 `com.tencent.wecarflow 3.2.1.174`，含 `FusionService`、`IntraVrLogicService`、云代理/MQTT 入口；同时含本地 Larklite/BTTS 与在线 TTS。云端 ASR 的实际报文仍待一次语音会话抓包 | 【实测+静态】 |
| 2 | **音频前端在硬件侧** | `MB_MBSpeechAgent` 带 `libfm1388.so`、`libfm1388hal.so`、`libfmrec_1388.so`，支持 FM1388 独立音频前端路线；4 麦阵列的具体 PCM/AEC 输出仍由 P0 验证 | 【静态，P0 待验证】 |
| 3 | **系统级常驻** | 原厂进程有优先级和保活，第三方 APK 没有 | 【静态】 |

### 3.4 为什么"更好"和"更轻量"在这台车机上互斥

数据来自 `docs/01-model-matrix.md`（PC 实测，车机列为 ×6~10 劣化系数估算）：

| 方向 | 模型 | 体积 | PC RTF | 车机 RTF（估） | 中文 CER | 结论 |
|---|---|---|---|---|---|---|
| 更轻 | Moonshine Tiny | 30MB | 极快 | <0.05 | **36%** | 精度崩，只能做唤醒/检测 |
| 更轻（可用） | streaming-zipformer-zh-14M | 25MB | <0.02 | 0.1~0.15 | ~7% | 流式备选 |
| **甜点** | **sense-voice-zh-en-ja-ko-yue** | **228MB** | **0.032** | **0.2~0.3** | **~4.2%** | **主选，非自回归** |
| 更好 | FunASR-Nano（800M） | ~900MB | 慢 | >1.0 | ~3% | 8155 跑不动，排除 |
| 更好 | Qwen3-ASR-0.6B | ~700MB | 0.5+ | >1.5 | 最优 | 只能云端/手机，排除 |

### 3.5 就算模型再轻，卡点也不在模型

| 真卡点 | 数据 | 状态 |
|---|---|---|
| **TTS** | 本地最好的 VITS 车机 RTF 1.2+（5s 音频合成 6s）；Kokoro 车机 RTF 6~8 | 已改云端 |
| **音频前端** | 拿不到 ECNS 输出（结局 A/B/C 未定），要软件 AEC3，单核 +8~15% | P0 待验证 |
| **保活** | 第三方 APK 无系统优先级，易被杀 | 需 `cmd deviceidle whitelist` 等 |

### 3.6 两条路线算力分布对比

```
原车路线（不卡）                    自建路线（卡在端侧）
─────────────────                  ─────────────────
4 麦阵列采集（硬件）                4 麦阵列采集（拿不到 ECNS 输出）
   ↓                                  ↓
硬件 AEC + 波束成形（DSP/HAL）      软件 AEC3（单核 +8~15%）
   ↓                                  ↓
上传 PCM / 文本（端侧不推理）       本地 SenseVoice（RTF 0.2~0.3 压 900ms）
   ↓                                  ↓
云端 ASR + NLU + TTS（重活在这里）  本地 TTS（RTF 1.2+ 真卡点）
   ↓                                  ↓
回传音频 → 播放（系统级保活）       第三方 APK 保活（无优先级）
```

### 3.7 该复刻的是"架构"，不是"模型"

- 复刻原车路线 = **重活上云、端侧只留采集 + AEC + VAD + 上传**。这是它不卡的本质，方向正确。
- 真正的障碍不是技术，是**云端后端**：原车走腾讯云，appid/密钥在 supercar 包里。要么逆向出它的云接口（不稳、有风险），要么自建云（要钱/运维/延迟）。
- **没有云，才被迫本地跑模型，才有今天的算力困局。**
- 当前 README 已定 ASR 本地 + TTS 云端，是往这个方向走。若拿到云后端，可更彻底：ASR 也上云，端侧彻底不推理。

---

## 4. 模型选型矩阵（完整）

### 4.1 ASR

| 模型 | int8 体积 | PC RTF（实测） | 车机 RTF（估） | 中文 CER | 结论 |
|---|---|---|---|---|---|
| **sense-voice-zh-en-ja-ko-yue** | **228MB** + tokens 0.3MB | **0.032**（i7，4 线程） | 0.2~0.3 | ~4.2% | **主选**，非自回归，自带语种/情感/事件 |
| streaming-zipformer-zh-14M | 25MB | <0.02 | 0.1~0.15 | ~7% | 流式备选，只用于"边说边出字" |
| FunASR-Nano（800M, LLM 架构） | ~900MB | 慢 | >1.0 | ~3% | 8155 不可实时，排除 |
| Qwen3-ASR-0.6B | ~700MB | 0.5+ | >1.5 | 最优 | 只能云端/手机，排除 |
| Moonshine Tiny（27M） | 30MB | 极快 | <0.05 | ~36% | 中文太差，只能做唤醒/检测 |

> PC RTF 0.032 × 6~10 车机劣化 = 0.19~0.32，10 秒句子 2~3 秒出结果，**比 900ms 预算差**。车机上要么限制句长（≤8 字切段），要么 4 线程吃满大核。P2 第一件要压的就是这个数。

### 4.2 TTS

| 模型 | 体积 | PC RTF（实测） | 车机 RTF（估） | 结论 |
|---|---|---|---|---|
| kokoro-multi-lang-v1_1 int8 | 206MB | **1.302** | 6~8 | 实测太慢，排除 |
| vits-zh-hf-fanchen-C | 131MB | **0.230** | 1.2~1.6 | 勉强出声，5s 音频合成 6s+ |
| vits-piper-zh_CN-huayan-medium | 77MB | — | — | 失败：无 lexicon，sherpa-onnx 无法汉字转音素 |
| matcha-icefall-zh-baker | 75.6MB | 未测 | 0.2~0.4 | 缺 vocos-22khz-univ.onnx，GitHub 拉不到，待补 |
| zipvoice-distill-int8 | 186MB | 1.3~1.5 | >3 | 排除 |

> **重要结论：本地 TTS 在 8155 上大概率超预算。** 架构改为 ASR 全本地 + TTS 云（下行只传几十字节文本，回传 Opus 流，延迟 200~400ms）。常用短回复预合成 wav 缓存，命中率能到 60%+。

### 4.3 VAD / KWS

| 用途 | 模型 | 体积 | 说明 |
|---|---|---|---|
| VAD | silero_vad.onnx | 644KB | 掐尾静音；阈值 0.5，尾静音 300ms |
| KWS | sherpa-onnx-kws-zipformer-wenetspeech-3.3M | 32MB 包 | 3.3M 参数，单核 3~5%，P3 才用 |

### 4.4 意图 / LLM

| 方案 | 首 token | 结论 |
|---|---|---|
| 云 API（DeepSeek / 通义 / 自建） | 300~800ms | P2 默认 |
| 本地意图分类 + 槽位（10MB 级） | <50ms | 车控固定句式用它，比 LLM 稳 |
| Qwen3-0.6B int4 本地 | 1s+ | 8155 上只能做槽位，不能当对话主力 |

### 4.5 许可

- SenseVoice / FunASR：Apache-2.0，商用可
- Kokoro：Apache-2.0（v1.1 权重另有条款，落商用前复核）
- Matcha-icefall-zh-baker：Apache-2.0
- sherpa-onnx：Apache-2.0
- Silero VAD：MIT（商用需注意其非商用条款历史，落产品前复核）

---

## 5. 唯一真风险：音频通路（P0）

**整个项目只有这一个可行性问题：第三方 App 能不能拿到非静音的麦克风 PCM。** 其余（模型、延迟、保活）都是工程量问题。

### 5.1 判定树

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

### 5.2 三条结局对应的工程方案

| 结局 | 采集方式 | AEC | 交互能力 | 工作量 |
|---|---|---|---|---|
| A | `AudioRecord(VOICE_RECOGNITION)` | 硬件 | 可打断，全天候 | 最小 |
| B | `AudioRecord(MIC)` + WebRTC AEC3 | 软件 | 可打断，单核 +8~15% | 中，要调参考信号对齐 |
| C | root + `tinycap` 抓 `/dev/snd/pcmC*D*c`，或抓 speechserver 共享内存环 | 取决于抓到的是哪一级 | 半双工起步 | 大，且不稳定 |

### 5.3 验证命令（只读，按顺序）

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

项目已备好一键采集脚本：`tools/p0-audio-probe.sh`。

### 5.4 已排除的可能

- **不能靠"停用语音包"释放麦克风** —— 停用只影响 APK，不影响 HAL 路由。HAL 侧有没有独立 input，与 APK 死活无关。
- **不能靠 `AudioRecord.read()` 返回值判断成功** —— 静音流一样返回正数。必须落 wav 人耳听，或用 `sox stat` 看 RMS/峰值。
- **不要先改 audio_policy 试** —— 无写回通路，改坏了整机无声且难恢复。先只读，确认结局 C 才评估是否值得动。

### 5.5 其他 P0 待验证项

| 项 | 为什么关键 | 验证手段 |
|---|---|---|
| 是否有厂商私有 audio source | 有 → 标准 AudioRecord 可能拿到静音 | 反编译 supercar 的 `.so` strings |
| 停用语音包后按键广播是否还发 | 发送方可能就是被 disable 的包 | `logcat` 抓广播 |
| RAM 总量 / 可用 | 8155 常见 8G/12G，决定能否同时跑导航+投屏+语音 | `/proc/meminfo` |
| 8155 实际单核性能 | 决定 ASR 线程数和 RTF | 车机跑 `sysbench` 或 sherpa-onnx bench |
| 通话抢占 mic 后能否恢复 | 常驻录音的最大隐雷 | 蓝牙通话中测 AudioRecord 状态 |

---

## 6. 延迟预算

目标：按键松手到听见第一个字 ≤2.5s；常驻唤醒时唤醒到听见回应 ≤2.0s。

| 环节 | 预算 | 优化手段 | 实测值 |
|---|---|---|---|
| 按键 → 开始录音 | 30ms | 广播收到即开 mic，不等 UI | P2 填 |
| 录音结束 → VAD 判定 | 300ms | 尾静音 300ms，可降到 200ms | P2 填 |
| 推理前处理（重采样/特征） | 20ms | 直采 16k，避免重采样 | P2 填 |
| ASR | 900ms | 4 线程 int8；句长 >12 字才分段 | P2 填 |
| 意图 / LLM | 600ms | 本地规则命中则 <50ms | P2 填 |
| TTS 首包 | 700ms | 短句优先合成；按标点切段流水线 | P2 填 |
| 播放起播 | 40ms | `AudioTrack` 低延迟模式，buffer 40ms | P2 填 |
| **合计** | **2.6s** | | |

**打点**：统一用 `SystemClock.elapsedRealtimeNanos()`，不要用 `System.currentTimeMillis()`（NTP 跳变）。每个点同时写 logcat 和 `/data/local/voice/latency.csv`，跑 100 次出 p50/p95，**只看 p95**。

**优化优先级（按收益/成本比）**：

1. TTS 首包 —— 按标点切句，第一段 ≤15 字先合成先播，感知延迟 2.6s → 1.5s
2. LLM 换本地规则 —— 车控固定句式正则+槽位，命中跳过网络，省 500ms
3. VAD 尾静音 300→200ms —— 省 100ms
4. ASR 线程 2→4 —— 先测 2 线程是否够；4 线程会和导航抢核
5. 录音 buffer 20ms → 10ms —— 收益小，最后做

**反面清单**：

- 不要在 UI 线程调用 sherpa-onnx（同步阻塞）
- 不要在 `onCreate` 加载模型 —— 8155 上 SenseVoice 冷加载 1.5~3s，用独立线程预加载或懒加载+首次提示音
- 不要用 `Handler.postDelayed` 轮询做超时 —— 事件驱动，失败退避重试
- 不要一次性把整段 PCM 转 float 再喂 —— 边录边转

---

## 7. 已定决策

1. **不动 `/system`。** 无写回通路，成砖只能拆机走 QNX/EDL。全部部署走 `/data`，权限用 root 直接授。
2. **ASR 主干用 SenseVoice-Small int8。** 交互模型是"录完再识别"，offline 精度 > 流式延迟。
3. **TTS 改为云合成，本地只做缓存。** 本地 TTS 在 8155 上全部超预算。
4. **推理引擎统一 sherpa-onnx 2.0.3。** 一个 AAR 覆盖 ASR/TTS/VAD/KWS，省三套 runtime。
5. **APK 骨架暂不建。** AudioRecord 直采与 root+ALSA 直采代码结构不同，P0 定性后再建，避免返工。
6. **不训模型。** 车控词表用热词偏置 + 同音纠错映射表，一个下午搞定。
7. **不用 fp32 模型测。** PC 上跑 fp32 的车机跑不了，数字不可比。
8. **不在 PC 上试 FunASR-Nano / Qwen3-ASR 0.6B。** 价值在精度，车机没戏。

---

## 8. 阶段划分与状态

| 阶段 | 内容 | 出口条件 | 状态 |
|---|---|---|---|
| P0 | 通路定性：麦克风能不能拿到非静音 PCM、audio_policy 怎么配 | 一段人耳可听的 10s wav + 明确 input source 列表 | **待车机连通** |
| P1 | PC 端跑通：模型量化 CER / RTF | 自录 30 句有 CER，ASR/TTS 有 RTF | 本次准备 |
| P2 | 车机跑通：模型搬上 8155，按键触发，半双工 | 端到端 ≤2.5s，常驻 PSS ≤120MB | 未开始 |
| P3 | 常驻唤醒：KWS + AEC，可打断 | 误唤醒 ≤1 次/小时，唤醒→首字 ≤800ms | 未开始 |

PC 端判定标准：

| 指标 | 合格线 | 不达标怎么办 |
|---|---|---|
| SenseVoice CER（安静） | ≤6% | 检查录音是否 16k，模型是否 int8 |
| SenseVoice CER（车内噪声） | ≤12% | 上 VAD + 降噪，或换更强模型 |
| ASR RTF（PC） | ≤0.15 | 线程数、int8、句长切分 |
| TTS RTF（PC，Kokoro） | ≤0.4 | 降级 Matcha |
| TTS RTF（PC，Matcha） | ≤0.06 | 换更小模型 |

自录语料 30 条即可：车控短句 6 + 导航 5 + 媒体 4 + 闲聊 5 + 中英混 3 + 专名数字 4 + 噪声场景 3。命名 `01.wav` 配 `01.txt`（纯文本，无标点空格）。录音规格 16kHz/16bit/单声道，**必须用车上那套麦克风**。

---

## 9. 给接手 AI 的下一步建议

### 最高优先级（按顺序）

1. **跑 P0 音频通路探测** —— 这是唯一可行性问题。执行 `tools/p0-audio-probe.sh`，落 wav 人耳听 / `sox stat` 看 RMS。结局 A/B/C 决定后面全部工作量。
2. **确认原车云端接口** —— 反编译 `com.tencent.supercar` 的 `.so`，strings 搜云 ASR 域名 / appid / 密钥。若能复用，直接走云端路线，端侧彻底不推理，卡顿问题从根上消失。注意：有稳定性和合规风险，先评估再动手。
3. **PC 端跑 CER/RTF 基准** —— `poc/README.md` 流程，拿真实数字替换估算值。

### 别踩的坑

- 别在模型上抠那几百毫秒。模型的甜点已经选完（SenseVoice），再压是负收益。
- 别跳过 P0 直接建 APK。采集方式（AudioRecord vs ALSA 直采）决定代码结构，返工代价大。
- 别动 `/system` / `audio_policy_configuration.xml`。无写回通路，改坏只能拆机。
- 别把"停用语音包"当成拿到麦克风的手段。APK 死活与 HAL 路由无关。
- 别用耳麦录的语料算 CER。车内噪声下的表现才是真实表现。

### 一句话总结

**把重活挪回云端，路线就复刻完了；拿不到云，就先在 P0 把音频通路定性，别在模型上浪费时间。**

---

## 10. 文件索引

| 文件 | 内容 |
|---|---|
| `README.md` | 项目总览、设备基线、阶段划分、已定决策 |
| `docs/00-baseline.md` | 基线事实与约束、root 能力边界 |
| `docs/01-model-matrix.md` | 模型体积/RTF/CER 实测矩阵 |
| `docs/02-audio-path.md` | 音频通路判定树、P0 验证命令 |
| `docs/03-latency-budget.md` | 延迟预算、打点实现、优化优先级 |
| `docs/04-conclusions-and-handoff.md` | 本文档，结论与交接 |
| `poc/README.md` | PC 端基准流程、语料录制规范、判定标准 |
| `tools/p0-audio-probe.sh` | P0 一键采集脚本 |
