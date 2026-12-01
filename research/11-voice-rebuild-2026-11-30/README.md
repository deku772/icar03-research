# 11 — 自建语音助手方案与云端链路复核（2026-11-30）

替代 `com.tencent.supercar` / `com.tencent.wecarflow` 原车语音栈的可行性研究。
结论先行：**原车"不卡"靠的是架构而不是模型**——重活在云端，端侧只做音频前端；自建路线正确，但不能把"本地跑大模型"当成目标。

## 文档索引

| 文件 | 内容 |
|---|---|
| [00 — 基线与约束](00-baseline.md) | 已知实机事实、硬约束（无写回通路、块层只读）、可行性边界 |
| [01 — 模型矩阵](01-model-matrix.md) | ASR/TTS 候选模型的真实体积与 RTF，附 8155 选型判断 |
| [02 — 音频通路判定树](02-audio-path.md) | 唯一真风险：第三方 App 能否拿到非静音麦克风 PCM |
| [03 — 延迟预算与打点](03-latency-budget.md) | 端到端 ≤2.5s 的分解与埋点位置 |
| [04 — 技术结论与交接文档](04-conclusions-and-handoff.md) | 自包含交接：原车为什么流畅、现役语音包、架构决策、遗留风险 |
| [05 — 无 Wi-Fi 出口、多 APN 与语音云链路](05-network-and-cloud-path.md) | **本次核心**：蜂窝出口实测（`usb0` = CID 2 `CMIOT`）、多 APN、DNS/SNI 差异、云端下发为何不需要公网 IP |

## 设备基线

| 项 | 值 |
|---|---|
| 车型 / 车机型号 | iCAR 03 / S56_HQX |
| SoC | SA8155（4×A76 + 4×A55，约骁龙 855 车规版） |
| 系统 | Android 9 / API 28，kernel 4.14.156-perf |
| 虚拟化 | QNX Hypervisor guest，virtio_blk |
| SELinux | Permissive，Seccomp 0 |
| Root | 已获得：`/vendor/bin/mount_nfs.sh` 起免认证 telnetd，`/oemdata/xbin/su` 桥接 |
| 恢复能力 | 整卷备份有，**无写回通路** → 改分区 = 只能走 QNX 宿主 / EDL |

## 阶段划分

| 阶段 | 内容 | 出口条件 | 状态 |
|---|---|---|---|
| P0 | 通路定性：麦克风能不能拿到非静音 PCM、audio_policy 怎么配 | 一段人耳可听的 10s wav + 明确 input source 列表 | 待车机连通 |
| P1 | PC 端跑通：模型在电脑上量化 CER / RTF | 自录 30 句有 CER，ASR/TTS 有 RTF | 准备中 |
| P2 | 车机跑通：模型搬上 8155，按键触发，半双工 | 端到端 ≤2.5s，常驻 PSS ≤120MB | 未开始 |
| P3 | 常驻唤醒：KWS + AEC，可打断 | 误唤醒 ≤1 次/小时，唤醒→首字 ≤800ms | 未开始 |

## 已定决策

1. **不动 `/system`。** 无写回通路，成砖只能拆机走 QNX/EDL。全部部署走 `/data`，权限用 root 直接授。
2. **ASR 主干用 SenseVoice-Small int8。** 交互模型是"录完再识别"，offline 精度 > 流式延迟。
3. **TTS 改为云合成，本地只做缓存。** 实测 Kokoro RTF 1.30、VITS 0.23（本机 5900HS），乘车机劣化系数后本地 TTS 全部超预算。ASR 本地（0.032）、TTS 云端（200~400ms），下行只传文本。
4. **推理引擎统一 sherpa-onnx 2.0.3。** 一个 AAR 覆盖 ASR/TTS/VAD/KWS，省三套 runtime。
5. **APK 骨架暂不建。** AudioRecord 直采与 root+ALSA 直采的代码结构不同，P0 定性后再建，避免返工。

## 下一步

```bash
adb connect [device-ip]:5555
adb devices -l
```

连不上就直接在车机上 tar 出 `/system/app`、`/vendor/etc/audio_policy_configuration.xml` 用 HTTP 传出来。
