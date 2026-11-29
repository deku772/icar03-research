# ICCOA 无线投屏交互卡顿 —— 厂商反馈材料

日期：2026-11-18
反馈对象：ICCOA / OPPO Car+（手机端 source）团队
车机端：MiAuto v0.2.8（ICCOA CarLink 车机端实现）

---

## 一、一句话问题

无线 P2P 投屏存在明显交互延迟：**点击应用先卡约零点几秒才响应，滑动应用列表/地图不跟手**。同一套手机、同一车机，**USB 有线投屏完全流畅**，**亿联无线投屏也流畅**。所有可观测的网络层与车机解码层指标均健康，问题指向手机端 WFD source 的编码/打包/发送策略，需厂商侧介入定位。

---

## 二、环境与复现

| 项 | 值 |
|---|---|
| 车机 | iCAR 03，Qualcomm SA8155，Android 9，1920×1080@60 |
| 手机 | OPPO，Car+ `com.oplus.ocar` v17.32.4（416e0bc） |
| 车机端 | MiAuto v0.2.8，ICCOA SDK，`libovmsink.so` |
| 无线链路 | WiFi Direct（P2P），source `192.168.49.73:7236`，sink `192.168.49.1` |
| 有线链路 | USB / AOA，流畅 |
| 复现 | 无线连接后，点按任意应用、连续滑动应用列表或地图，稳定复现 |

---

## 三、关键对照：亿联流畅，ICCOA 卡

同一部手机、同一车机、同一 5GHz 热点（小米 15s Pro）：

| 维度 | 亿联（流畅） | ICCOA（卡） |
|---|---|---|
| 接收端 | `net.easyconn`，`libECSDK.so` | `libovmsink.so` |
| 协议族 | **同为 WFD**（`org.wfa.wfd1.0`、`wfd_uibc_capability`） | 同为 WFD |
| RTP 承载 | `RTP/AVP/TCP;unicast` + 明确 `setsockopt TCP_NODELAY` | `RTP/AVP/TCP;unicast;client_port=15550` |
| 网络 | STA：车机连手机热点（`wlan0`，10.181.20.x） | P2P：`p2p0`，192.168.49.x |
| 链路指标 | 正常 | RTT avg 7.8ms，0% 丢包 |
| 结果 | 流畅 | 卡顿 |

**结论：同为 WFD + TCP 仍体验不同 → 不是 WFD 协议本身的问题，也不是链路带宽问题。**

---

## 四、已完成排查（请勿重复，均已实测证伪）

| 假设 | 实测结果 | 判定 |
|---|---|---|
| 车机解码队列积压 | 141 次采样，峰值 19/512（3.7%），静止归零 | ❌ 排除 |
| ICCOA 走 UDP，切 TCP 可改善 | 车机声明与 SETUP 全是 `RTP/AVP/TCP`，手机 200 OK 确认 | ❌ 已走 TCP |
| P2P 链路质量差 | ping source：RTT avg 7.8ms，0% loss | ❌ 排除 |
| P2P 抖动比 STA 大 | 视频流中 P2P mdev=70ms，STA mdev=100ms（STA 更差） | ❌ 排除 |
| 码率被压死 | 静止 ~100Kbps，滑动 3–5Mbps，手机端动态自适应 | ❌ 排除 |
| 帧率 60→30 | 无改善 | ❌ 排除 |
| 分辨率 2K→1080P | 无改善 | ❌ 排除 |
| 2.4G / 5G 频段 | 无改善 | ❌ 排除 |
| UIBC 触摸回传异步化 | 无改善 | ❌ 排除 |
| 车机 `setSupportLowLatencyDecodingMode(true)` | 早已开启 | 无效 |

---

## 五、关键取证原文

### 5.1 RTSP 协商（车机 logcat，2026-11-17 20:57）

```
I WifiDisplaySink: wfd_client_rtp_ports: RTP/AVP/TCP;unicast 19000 0 mode=play
I WifiDisplaySink: ovm_control_capability: supported
I WifiDisplaySink: wfd_audio_latency: 476
I WifiDisplaySink: wfd_av_raw_packet: true
I WifiDisplaySink: ovm_control_capability:port=7236
I WifiDisplaySink: sink->source :setup request = 'SETUP rtsp://192.168.49.73/wfd1.0/streamid=0 RTSP/1.0
I WifiDisplaySink: Transport: RTP/AVP/TCP;unicast;client_port=15550
I WifiDisplaySink: transport: RTP/AVP/TCP;unicast;client_port=15550;server_port=31820
```

关注点：
- `wfd_audio_latency: 476`（476ms 音频延迟声明）
- `wfd_av_raw_packet: true` + `ovm_control_capability:port=7236`（ICCOA 私有 AV 原始包通道）
- 传输已是 TCP；`libovmsink.so` 内有 4 种 Transport 变体（3 TCP + 1 UDP），源码路径 `WifiDisplaySink.cpp:912`

### 5.2 链路与吞吐

```
p2p0 ping 192.168.49.73: RTT avg 7.8ms, 0% packet loss
p2p0 RX: 静止 ~100Kbps；滑动 400–600 KB/s（约 3–5Mbps）
解码队列（VideoQueueManager，容量 512）：max 19, avg 2.46, 88/141 采样为 0
```

### 5.3 手机端关闭热点（阻断 STA 方案）

OPPO Car+ 一旦进入无线投屏，**主动关闭自身热点**。因此"车机连手机热点（STA）"模式的链路在投屏启动瞬间即消失。亿联手机端 App 不关热点，可以全程 STA。这是两套方案无法对齐的硬差异。

---

## 六、请厂商确认 / 支持的事项（按优先级）

### P0 — 端到端时延分解（最关键）

提供手机端 source 的逐帧调试日志或时间戳接口，拆解一帧从**采集 → 编码 → 打包 → 发送 → 车机接收 → 解码 → 呈现**各段耗时。当前车机侧只能看到"帧已到、队列空"，无法判断延迟落在哪一段。

重点确认：
1. 编码缓冲 / B 帧 / 前瞻（lookahead）是否开启；是否可关闭或减小
2. 打包策略：是否攒多帧一起发（gather/batch）；发送调度间隔
3. RTP over TCP 连接是否启用 `TCP_NODELAY`（亿联侧已确认启用；Nagle 积帧会造成"滑动不跟手"）
4. 滑动场景（画面剧烈变化）时编码策略是否切换到高延迟档（如提高质量/缓冲）

### P1 — 私有通道与音频延迟

5. `wfd_av_raw_packet=true` 与 `port=7236` 私有通道的缓冲/重传策略是什么？能否关闭或调浅？
6. `wfd_audio_latency=476` 是否为实际呈现值？音视频不同步是否会影响触控反馈主观感受？

### P2 — 模式与配置开放

7. 是否提供官方"低延迟投屏"配置或固件更新？
8. 是否可让 Car+ 在投屏时**保留热点**，允许车机以 STA 方式接入（复用亿联已验证的低延迟链路）？
9. 是否可暴露码率 / 编码延迟优先级的调节接口，供车机端按场景选择？

---

## 七、我方可提供的配合

- 车机 ADB 在线，可实时抓 logcat（已开 `WifiDisplaySink` / `RTSP` / `RemoteDisplay` VERBOSE）
- 可按厂商要求打补丁版 APK，在车机侧加打点验证
- 可提供上述完整 logcat（`wfd_rtsp_trace.log`，346KB）、队列采样（`diag_queue_20261117.log`）、亿联 APK（`easyconn.apk`）用于对照
- 可配合做逐帧抓包对标（需车机侧部署 tcpdump）

---

## 附：排查边界声明

以上"已排除项"均为实测结论，非推测。未被证实的部分已明确标注为"请厂商确认"。我方的判断是：**瓶颈大概率在手机端 source 的编码/打包/发送策略，或私有通道的缓冲策略**；车机端可配置项（队列、帧率、分辨率、UIBC、传输模式、频段、低延迟解码）已全部验证无效。
