# 01 — 模型矩阵

体积为 2026-11-30 从 hf-mirror 实测（HF API 的 tree 返回的真实字节数），只算 int8 + 必需文件。
RTF = 合成/识别耗时 ÷ 音频时长，越小越快。车机列为 8155 四核 int8 的**估算**，P2 阶段实测替换。

## ASR

| 模型 | int8 体积 | PC RTF（实测） | 车机 RTF（估） | 中文 CER | 结论 |
|---|---|---|---|---|---|
| **sense-voice-zh-en-ja-ko-yue** | **228MB** + tokens 0.3MB | **0.032**（i7，4 线程） | 0.2~0.3 | ~4.2% | **主选**，非自回归，自带语种/情感/事件 |
| streaming-zipformer-zh-14M | 25MB（enc 21.6 + dec 1.9 + join 1.8） | <0.02 | 0.1~0.15 | ~7% | 流式备选，只用于"边说边出字" |
| FunASR-Nano（800M, LLM 架构） | ~900MB | 慢 | >1.0 | ~3% | 8155 上不可实时，排除 |
| Qwen3-ASR-0.6B | ~700MB | 0.5+ | >1.5 | 最优 | 只能放云端或手机，车机排除 |
| Moonshine Tiny（27M） | 30MB | 极快 | <0.05 | ~36% | 中文太差，只能做唤醒/检测 |

> 实测 PC 上 RTF 0.032，比我原先估的 0.012~0.05 更可信。乘 6~10 的车机劣化系数 → 0.19~0.32，10 秒句子 2~3 秒出结果，**比我给的 900ms 预算差**。
> 这意味着车机上要么限制句长（≤8 字切段），要么上 4 线程吃满大核。P2 第一件要压的就是这个数。

## TTS（实测在本机 5900HS / 4 线程，21 字句）

| 模型 | 体积 | PC RTF（实测） | 车机 RTF（估） | 结论 |
|---|---|---|---|---|
| kokoro-multi-lang-v1_1 int8 | 206MB（model 114 + voices 53.8 + 词典） | **1.302** | 6~8 | **实测太慢，排除** |
| vits-zh-hf-fanchen-C | 131MB，187 说话人，16kHz | **0.230** | 1.2~1.6 | 勉强能出声，但 5s 音频要合成 6s+ |
| vits-piper-zh_CN-huayan-medium | 77MB | — | — | 失败：无 lexicon，sherpa-onnx 无法把汉字转音素 |
| matcha-icefall-zh-baker | 75.6MB | 未测 | 0.2~0.4 | 缺 vocos-22khz-univ.onnx，GitHub 拉不到（连接被重置），待补 |
| zipvoice-distill-int8 | 186MB | 1.3~1.5 | >3 | 排除 |

> **重要结论：本地 TTS 在 8155 上大概率超预算。**
> ASR 0.032 → 车机约 0.2，10 秒语音 2 秒出字，能接受；
> TTS 最好的 VITS 也要 0.23 → 车机 1.2+，5 秒音频合成 6 秒，不能接受。
>
> 所以架构要改：**ASR 全本地，TTS 走云**。下行只传几十字节文本，回传 Opus 流，延迟 200~400ms，音质远超本地小模型，流量几乎可以忽略。
> 常用短回复（"好的""已打开""正在导航"）预先本地合成成 wav 缓存，命中率能到 60% 以上，进一步省流量和延迟。
> Matcha 补上 vocoder 后再测一轮；如果 8155 上 RTF ≤0.5，可以退化成"本地 TTS + 云端兜底长句"。

## VAD / KWS

| 用途 | 模型 | 体积 | 说明 |
|---|---|---|---|
| VAD | silero_vad.onnx | 644KB | 掐尾静音，省 ASR 算力；阈值 0.5，尾静音 300ms |
| KWS | sherpa-onnx-kws-zipformer-wenetspeech-3.3M | 32MB 包 | 3.3M 参数，单核 3~5%，P3 才用 |

## 意图 / LLM

| 方案 | 首 token | 结论 |
|---|---|---|
| 云 API（DeepSeek / 通义 / 自建） | 300~800ms | P2 默认，延迟可接受 |
| 本地意图分类 + 槽位（10MB 级） | <50ms | 车控固定句式用它，比 LLM 稳 |
| Qwen3-0.6B int4 本地 | 1s+ | 8155 上只能做槽位，不能当对话主力 |

## 许可

- SenseVoice / FunASR：Apache-2.0，商用可
- Kokoro：Apache-2.0（v1.1 权重另有条款，落商用前复核）
- Matcha-icefall-zh-baker：Apache-2.0
- sherpa-onnx：Apache-2.0
- Silero VAD：MIT（商用需注意其非商用条款历史，落产品前复核）
