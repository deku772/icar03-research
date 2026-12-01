# 05 — 无 Wi-Fi 出口、多 APN 与语音云链路

> 2026-11-30 对 `[device-ip]:5555` 的实机复核。
> 证据等级：【实测】设备返回或对照请求；【静态】APK/配置证据；【推断】仍需一次真实语音会话闭环。
> **17:40 后续修正：** 受控短断实验已确认 `usb0` 当前出口是 CID 2 `CMIOT`，不是 CID 3；后续还观测到 CID 1 车企 APN 激活。本文保留下方早时快照，完整实验见 [13 — 借用厂商 APN 跑娱乐流量](../13-cellular-apn-borrowing-2026-11-30.md)。

## 0. 最短结论

1. **这台 Android 车机不直接管理 SIM/APN。** 没有 `rmnet*`、`phone`、`telephony.registry` 和 APN ContentProvider。蜂窝模块通过 USB CDC Ethernet 暴露成 `usb0`。
2. **蜂窝不是“只有无线链路还通”。** 早时快照中 CID 2/3 数据 APN 均激活并获得 IP；后续又观测到 CID 1，IMS CID 8 也激活。
3. **通用物联网 APN 与车企定制 APN 并存。** 后续受控实验确认 Android `usb0` 固定走 CID 2 通用 `CMIOT`；CID 1/3 是车企定制上下文。
4. **无 Wi-Fi 时仍有部分公网能力。** 绑定 `usb0` 后，公网 ICMP、DNS、百度和当时测试的腾讯主站 HTTPS 成功；后续多站点复测证明存在动态目的地址限制，不是全公网。
5. **语音云“下发”不需要公网入站。** 云端结果沿车机主动建立的 TCP/TLS/MQTT 长连接返回，模块负责 NAT/转发。
6. **现役语音不是旧 `com.tencent.supercar` 单包。** 主包是 `com.tencent.wecarflow 3.2.1.174`；TTS 是本地 + 在线混合，不是全部云合成。
7. **`usb0` 的 APN 映射已闭环，真实语音会话仍待抓包。** 掉 CID 2 后 `usb0` 全断，恢复后业务恢复，证明 Android 蜂窝出口是通用 `CMIOT`；但原车语音在 Wi-Fi 可用时也会走 `wlan0`，具体 ASR 报文与选路策略不能仅凭长连接推断。

---

## 1. Android 看到的真实网络拓扑

【实测】当前接口：

| 接口 | 地址 / 对端 | 作用判断 |
|---|---|---|
| `wlan0` | `[device-ip]/24`，网关 `[wifi-gw]` | 当前 Wi-Fi，SSID `AndroidAP`；Android 默认网络 102 |
| `usb0` | `[tbox-ip]/24`，网关 `[tbox-gw]` | Neoway 蜂窝模块；Android Ethernet 网络 100 |
| `eth0` | `[pc-ip]/24`，对端 `[pc-gw]` | QNX/车内虚拟网络；无公网默认路由 |
| `lo` / `dummy0` 等 | 本地/系统用途 | 非公网出口 |

【实测】`usb0` 设备身份：

- USB VID:PID：`2949:7252`
- Manufacturer / Product：`Neoway`
- 驱动：`cdc_ether`
- 状态：`operstate=up`、`carrier=1`、MTU 1500
- 同时暴露 `ttyACM1`、`ttyACM2`；本次只在 `ttyACM1` 做标准 AT 只读查询。
- `android.hardware.tbox@1.0-service` 与 `[tbox-gw]:60000` 通信。

因此更准确的路径是：

```text
Android App
   ↓
Android 网络选择（Wi-Fi / Ethernet）
   ↓ wlan0 或 usb0
Neoway 模块（Android 看不到内部 APN 路由）
   ↓ CID 2（Android 数据实际出口）/ CID 1、CID 3（车企上下文）/ IMS
中国移动核心网
   ↓
公网或车企/业务专网
```

**工程含义：自建 App 不能只监听 `TRANSPORT_CELLULAR`。** 这台车机的蜂窝能力在 Android 中表现为 `TRANSPORT_ETHERNET`。应以 `NET_CAPABILITY_INTERNET`、默认网络回调和实际云连通性为准。

---

## 2. 多 APN：不是推测，是模块直接返回

【实测】`AT+COPS?` 返回 `46000`，中国移动；`AT+CSQ` 返回 `26,99`，当前信号良好。

【实测】`AT+CGACT?`：早时快照 CID 2、3、8 全部为 `1`；后续复测为 CID 1、2、3、8 全部激活。CID 1 与 CID 3 都是车企 APN，说明旧的双 APN 模型不完整。

| CID | APN | PDP 地址 | PDP DNS | 当前结论 |
|---|---|---|---|---|
| 1 | 车企定制 APN | 已分配 | — | 后续观测到激活；未单独做掉线对照（CID 2 已定论，无需再断车企通道） |
| 2 | `CMIOT` / `CMIOT.MNC013.MCC460.GPRS` | `[pdp-ip-cmiot]` | `223.87.253.100`、`223.87.253.253` | 中国移动物联网通用 APN |
| 3 | `CMIOTQRSYC.AH` / `CMIOTQRSYC.AH.MNC013.MCC460.GPRS` | `[pdp-ip-cmiotqrsyc]` | `211.138.180.4`、`211.138.180.5` | 车企定制物联网 APN，高置信；具体业务定义待确认 |
| 8 | `IMS` | 已分配 IPv6 | — | 运营商 IMS 数据上下文 |

### 对“没续费”的修正

“没续费”可能只影响用户购买的娱乐流量包、账户权益或公网业务，并不会自动删除车企物联网 PDP 上下文。当前实测甚至 CID 2 也仍激活，所以不能把车机界面上的“无流量/未续费”直接等同于“SIM 数据面已停”。

同样，也不能从设备侧反推“永远不扣费”或“所有公网流量免费”。**PDP 激活、计费账户状态、业务授权、云端应用鉴权是四个不同层面。**

---

## 3. `usb0` 到底通不通：分层实测

以下请求均显式绑定 `usb0`，不是借用当前 Wi-Fi 默认路由。

| 测试 | 结果 | 能证明什么 |
|---|---|---|
| `ping -I usb0 223.5.5.5` | 3/3，约 27–35ms | T-Box 到公网 IP 的 ICMP 双向可达 |
| `ping -I usb0 112.53.1.213` | 2/2，约 69ms | 到腾讯移动侧节点的 IP 层可达 |
| 经 `[tbox-gw]` 查询 `gw.tai.qq.com` 等 | 全部有应答 | T-Box DNS 代理可用 |
| `https://www.baidu.com/` | TLS 校验通过，HTTP 200 | 至少百度完整上下行可用 |
| `https://www.tencent.com/` | TLS 校验通过，HTTP 200 | 至少部分腾讯公网业务完整可用 |
| `https://gw.tai.qq.com/ping` | TCP 443 成功，TLS ServerHello 等待超时 | 该路径存在业务/节点/协议差异，不能笼统称为“全网正常” |
| `https://wecarproxy.sparta.html5.qq.com/` | TCP 443 成功，TLS ServerHello 等待超时 | 同上 |
| 同一 `gw.tai.qq.com` 节点改走 `wlan0` | TLS 校验通过，HTTP 200 | 证明不是该腾讯节点全局故障 |
| `http://connect.rom.miui.com/generate_204` | TCP 80 成功，但 HTTP 无响应 | 解释 Android 为何不把 `usb0` 标为 `VALIDATED`；不等于完全无网 |

T-Box DNS 实时返回的节点示例：

- `gw.tai.qq.com` → `112.53.1.213`、`112.53.3.233`、`112.53.1.114`、`112.53.1.126`
- `wecarproxy.sparta.html5.qq.com` → `112.60.20.160`、`120.232.130.20`
- `aiwx.html5.qq.com` → `120.232.32.37`、`120.232.32.111`

### 目前不能下的结论

- 不能说“语音云一定被运营商封了”。本次 curl 只是通用 HTTPS 客户端，原车还可能使用 HTTPDNS、专用节点、MQTT/自定义长连接或其他端口。
- 不能说“CID 3 就是语音专用”。名称和多 APN 架构支持这个方向，但缺少真实语音流与 CID 的映射。
- 不能说“只掐了应用认证”。部分腾讯 TLS 在应用鉴权之前就没有完成，说明至少还存在路径或协议层差异。
- 也不能说“整个 4G 只有认证残留”。两个 APN 均已激活且有 IP，公网 HTTPS 已成功。

---

## 4. 云端为什么还能处理并“下发”

### 4.1 请求/响应路径

```text
车内多麦 / FM1388 音频前端
   ↓
MBSpeechAgent / MBSpeechService
   ↓
wecarflow:intraspeechserver（Fusion / InterVrLogic）
   ↓ 上行音频、特征或中间结果（具体编码待抓包）
usb0 → Neoway → CID 2（CMIOT，已实测确认）→ 腾讯云
   ↓
云端 ASR / NLU / 内容服务
   ↓ 沿同一条已建立连接返回文本、意图、音频或指令
Neoway NAT/转发 → usb0 → wecarflow
   ↓
本地 TTS 或在线 TTS → AudioTrack / 车控执行
```

【实测】即使 Wi-Fi 当前是默认网络，仍能看到：

- `com.tencent.wecarflow:coreService`：`[tbox-ip]` ↔ `157.255.4.166:9000`，`ESTABLISHED`
- `com.tencent.weixiniot:coreService`：`[tbox-ip]` ↔ `183.47.100.69:9000`，`ESTABLISHED`

这证明 `usb0` 上存在可用的长连接和云端下发通道。它们属于 WeCar/车联核心，不应当直接冒充“一次语音 ASR 会话”的证据。

### 4.2 为什么不需要车机有公网 IP

车机先向云端发起连接，运营商 NAT 和 Neoway 保存这条会话的映射。云端只向既有连接回包，不会主动访问 `[tbox-ip]` 或 PDP 私网地址。持续推送则由 MQTT/WebSocket/自定义 TCP 长连接维持。

---

## 5. 现役语音包与本地/云端分工

### 5.1 包与服务

【实测】旧包状态：

- `com.tencent.supercar`：`enabled=3`，已禁用。
- 日志出现 `Unable to start service ... SuperCarInnerService ... not found`。
- 因而旧文档只围绕 supercar 找现役云接口已不合适。

【实测/静态】现役主包：

- `com.tencent.wecarflow 3.2.1.174`
- 路径：`/data/app/com.tencent.wecarflow-.../base.apk`
- 相关进程：`:intraspeechserver`、`:coreService`
- 组件：`FusionService`、`IntraVrLogicService`、`OnlineTtsService`、`LocalTTSProxy`

其他音频组件：

- `com.mengbo.mbspeechserver`
- `com.mengbo.speechagent`
- `com.mengbo.aiservice`
- `libfm1388.so`、`libfm1388hal.so`、`libfmrec_1388.so`：支持独立 FM1388 音频前端的判断。

### 5.2 云入口

【静态】APK 中包含：

- `wecarproxy.sparta.html5.qq.com`
- `wecarplat.map.qq.com`
- `gw.tai.qq.com/ping`
- `aiwx.html5.qq.com/api/tts`
- `mqtthalley.sparta.html5.qq.com`
- `mqtthalley.wecar.map.qq.com`
- `mqttlink.map.qq.com`
- `dns.tai.tencent.com`

### 5.3 TTS 不是全云端

【静态】现役包包含：

- `lib/arm64-v8a/libsynthesizer.so`
- `lib/arm64-v8a/libbtts_imp.so`
- `com.tencent.btts.engine.offline.NNEngine`
- `com.tencent.btts.engine.online.HttpEngine`
- `com.tencent.wecarflow.tts.LocalTTSProxy`
- `com.tencent.wecarflow.tts.OnlineTTSProxy`
- `assets/larklite/.../base_v3.3.6_for_lstm.trf` 约 5.2MB
- 4 个音色模型，各约 3.9–4.2MB

结论：原车具备真正的本地 TTS 引擎和模型，同时保留在线 TTS。它可能与自建的 Kokoro/VITS 路线性能和授权完全不同，不能拿后者的实测 RTF 推断原车本地 TTS 一定超预算。

---

## 6. 下一次真实语音会话要抓什么

目的只有一个：把“语音会话 → Android socket → `usb0` → Neoway CID”连起来。

1. 保持当前 ADB 可用，记录语音前 socket。
2. 按一次方向盘语音键，说一句固定测试语句。
3. 语音进行中、结束后各抓一次 socket 和日志。
4. 若新增连接仍只显示 `usb0`，继续读取 Neoway 的 CID 路由/统计；Android 侧无法直接区分 CID 2 与 CID 3。
5. 若需要 TLS 元数据，在 `usb0` 只抓 IP、端口、SNI 和包长即可，不需要解密语音内容。

基础命令：

```bash
adb -s [device-ip]:5555 shell "/oemdata/xbin/su -c 'date; netstat -Wntup | grep -iE \"wecarflow|speech|supercar\"; cat /proc/net/dev'"
adb -s [device-ip]:5555 shell "/oemdata/xbin/su -c 'logcat -d -v threadtime | grep -iE \"intraspeech|fusion|wecarproxy|asr|tts|mqtt|net_req\" | tail -500'"
```

当前 ADB 依赖 Wi-Fi。要验证“拔 Wi-Fi 后 Android 默认网络如何切换”，应先准备 USB ADB 或车机本地采集脚本，避免直接断掉唯一调试通道。

---

## 7. 对自建语音项目的直接影响

1. 网络类型判断使用 `NET_CAPABILITY_INTERNET`，不要寻找 Android `CELLULAR`。
2. 不把 Android 的 `VALIDATED` 当作唯一可用标准；这台车机的 `usb0` 探测页失败，但实际 HTTPS 可以成功。
3. 自建云必须自己测 DNS、TCP、TLS、WebSocket/MQTT 全链路，不能因 ping 成功就宣布可用。
4. 开发期优先使用可控制的热点/自有 SIM。车企专用 APN 是否允许第三方流量、是否长期开放，设备实测不能保证账户策略。
5. 原车云复用的研究对象改成 `wecarflow 3.2.1.174` 及其 Fusion/TAES 组件，不再只研究已禁用的 supercar。
6. 本地 TTS 应增加对原车 Larklite/BTTS 的只读性能与调用边界评估；它是现成参考，不代表可以直接提取或复用其模型和授权。

## 8. 本次本地产物

- `research/apks/wecarflow-3.2.1.174.apk`
- `research/apks/MB_SPeechService.apk`
- `research/apks/MB_MBSpeechAgent.apk`
- `research/apks/MB_TboxService.apk`

以上 APK 仅用于当前自有设备的静态分析。文档没有记录账号令牌、SIM 唯一标识或云密钥。
