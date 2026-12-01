# 13 — 借用厂商 APN 跑娱乐流量：可行性、判据与代价

> 2026-11-30。承接 [05 — 无 Wi-Fi 出口、多 APN 与语音云链路](11-voice-rebuild-2026-11-30/05-network-and-cloud-path.md) 的实测。
> 证据等级：【实测】设备返回；【静态】APK/配置；【推断】待验证。

## 0. 实测定论

1. **Android 没有 APN 可选项。** 无 `phone` / `telephony.registry` / `carriers` provider，只有一块 `usb0`（Ethernet transport）。
2. **本次不是双数据 PDP，而是 CID 1/2/3 三条数据上下文同时激活，另有 IMS CID 8。** CID 1/3 都是车企定制 APN，CID 2 是通用 `CMIOT`。
3. **受控短断实验确认 `usb0` = CID 2 `CMIOT`。** 掉 CID 2 后 ping 全丢、高德/百度 HTTPS 全超时；恢复后 ping 3/3、高德 302、百度 200。
4. **当前没有“借车厂 APN”。** Android 已经在走通用物联网通道；车企 CID 1/3 虽激活，但不是 `usb0` 当前出口。
5. **落地手段在 Android 选路，不在 APN**：`requestNetwork(TRANSPORT_ETHERNET)` + `bindProcessToNetwork`，或 root 下 `ip rule` 按 UID 分流。
6. **CID 2 也不是全公网。** 百度、高德、AutoNavi、阿里云可完成 HTTPS；腾讯、QQ、喜马拉雅、Cloudflare 等在 TLS 阶段被重置。能否用于自建语音取决于云域名的动态准入策略。

## 1. 当前 PDP 快照

【实测】Neoway N725，`AT+COPS?` = 中国移动 `46000`，`AT+CSQ` = `26,99`。`AT+CGACT?`：

| CID | APN | 本次判定 |
|---|---|---|
| 1 | `cmiotqrsyc.ah` | 车企定制 APN；非 `usb0` 当前出口 |
| 2 | `CMIOT` | 通用物联网 APN；**`usb0` 当前出口** |
| 3 | `CMIOTQRSYC.AH` | 车企定制 APN；非 `usb0` 当前出口 |
| 8 | `IMS` | 运营商 IMS，IPv6；未动 |

CID 1 是早前快照漏掉的上下文。因为掉 CID 2 已经让 `usb0` 全断，所以未再短断 CID 1/3，避免影响车企业务。

## 2. 定论实验与恢复

### 2.1 对照结果

基线：

```text
https://www.amap.com/  -> 302
https://www.baidu.com/ -> 200
```

执行：

```bash
printf 'AT+CGACT=0,2\r' | /vendor/bin/busybox microcom -t 4000 /dev/ttyACM1
```

返回 `OK`、`+CGEV: ME PDN DEACT 2`、`NO CARRIER PS`。随后：

```text
ping -I usb0 223.5.5.5 -> 2/2 丢包
高德 HTTPS              -> 000，连接超时
百度 HTTPS              -> 000，连接超时
```

这足以排除 `usb0` 当前走 CID 1/3 或按目的地址在 CID 2/3 间分流的可能。

### 2.2 恢复验证

`AT+CGACT=1,2` 后 `CGACT?` 立即显示 CID 2 active，PDP 地址也重新分配，但 `usb0` 并未立即恢复；补做 ECM/RNDIS 链路恢复后业务才通。最终验证：

```text
AT+CGACT?               -> CID 1/2/3/8 全 active
ping -I usb0 223.5.5.5 -> 3/3，28–52ms
高德 HTTPS              -> 302
百度 HTTPS              -> 200
```

**恢复判据必须是 ping + HTTPS，不能只看 `CGACT?`。** `AT+ZGACT=1,2` 在恢复过程中返回 `ERROR`，与链路自动恢复存在时序交叠，因此不把它单独记成确定有效的恢复命令。

### 2.3 流量账

开机约 39 分钟时，`usb0` RX 9.78MB / TX 2.66MB。`xt_qtaguid`：

| UID | 对应应用 | RX / TX | 说明 |
|---|---|---:|---|
| 1000 | 高德、系统、多个车厂服务共享 | 4.96MB / 1.02MB | 最大头；共享 UID，不能全算到高德 |
| 10031 | `com.tencent.wecarflow` | 17,978B / 77,627B | 合计约 96KB，不是大头 |
| 10048 | `com.tencent.weixiniot` | 2,182B / 12,093B | 小额长连接 |
| 10052 | `com.tencent.mm` | 6,916B / 32,399B | 小额流量 |

活动连接显示高德曾同时走 Wi-Fi 与 `usb0`；`wecarflow:coreService`、`weixiniot:coreService` 当时走 Wi-Fi。因此“原厂语音永远绑定蜂窝”不成立。

### 2.4 目的地址准入

| 结果 | 站点 |
|---|---|
| 完整 HTTPS | 百度 200、阿里云 403、AutoNavi 301、高德 302 |
| TLS/HTTP 被重置或超时 | 腾讯、QQ、喜马拉雅、Cloudflare、`myip.ipip.net`、百度 IP 查询 API |

403/301/302 仍证明 TLS 和 HTTP 已完整建立。此前会话腾讯主站曾成功，本次失败，说明不能简化成固定白名单，还可能涉及节点或动态策略。

## 3. 怎么让指定 App 走 `usb0`

手段在 Android 侧，与 APN 无关——核心是让 App 无视 Wi-Fi 强制走 `usb0`。

**路线一（推荐，无需 root）**：`ConnectivityManager.requestNetwork(TRANSPORT_ETHERNET)` + `bindProcessToNetwork`。系统仍认 Wi-Fi 为默认网，只有本进程 socket 走模块出口。

```java
NetworkRequest req = new NetworkRequest.Builder()
    .addTransportType(TRANSPORT_ETHERNET)
    .addCapability(NET_CAPABILITY_INTERNET)
    .build();
cm.requestNetwork(req, callback);   // callback.onAvailable -> cm.bindProcessToNetwork(net)
```

**路线二（root，可按 UID 分流）**：

```bash
ip route add default dev usb0 table 1001
ip rule add fwmark 0x1001 lookup 1001
iptables -t mangle -A OUTPUT -m owner --uid-owner 10xxx -j MARK --set-mark 0x1001
```

导航/音乐/语音 App 的 UID 标进去，系统 OTA、应用商店留在 Wi-Fi；反过来也能做。

**模块侧换 PDP**：只导出一个 `usb0`，说明模块只给 Android 一条出口，Android 无法选 APN。要换只能走模块私有 AT 命令改默认 PDN，或改 T-Box 服务配置，两者都影响车控业务，不建议动。

## 4. 使用的真实代价

1. **不是全公网**：多个站点已在 TLS 阶段被重置。绑定成功只解决选路，不解决目的地址准入。
2. **吞吐不可测，但这本身是结论**：所有可达目标只返回 ≤7KB 的小响应（百度 logo 6617B/0.32s、高德瓦片 103B/0.25s），找不到允许下载的大文件；Cloudflare 测速域名被重置，`mirrors.aliyun.com:80` 超时。Wi-Fi 对照约 320KB/s。**没有可测量带宽 = 不适合承载流媒体与大文件**。
3. **准入不稳定，同一域名几十秒内会变**：17:48 `https://www.baidu.com/` = 200/0.40s，17:49 同域名图片即连接超时；17:35 高德 302，17:50 超时；而 `*.danuoyi.tbcache.com`（高德瓦片）持续可达。ICMP 全程 0% 丢包、RTT 27–44ms，说明限制在 TCP/TLS 层，且按解析出的 IP/节点判定，不是固定域名白名单。
4. **单次 TLS 建连约 250ms**（20 次瓦片请求稳定 0.24–0.30s/次，每次新建连接）。语音上行必须长连接复用，否则首字延迟被握手吃掉。
5. **计费归于 `CMIOT` 对应账户**：当前没有走车厂 APN，不能把可用流量描述成“车厂免费送”。PDP 激活、账户余额、套餐权益、应用鉴权仍是四层。
6. **已有车厂与高德业务在走 CID 2**：`cherymember:pushcore`、`usercenter` 和高德都出现 `usb0` 连接。大流量迁移前应确认准入和吞吐，避免挤掉现有业务。

## 5. 对本项目的结论

- 无 Wi-Fi 时，自建 App 可用 `requestNetwork + bindProcessToNetwork` 绑定 `usb0`，不需要 root；但 **ASR/TTS 云域名必须逐个实测**，当前不能默认腾讯云端点可通。
- 当前不存在“借厂商 APN 跑娱乐流量”：已经在走的只是 CID 2 通用 `CMIOT`。能否继续用取决于该物联网账户的套餐和动态目的策略。
- 若要改走 CID 1/3，只能改 Neoway 模块的 ECM 默认 PDN 或 T-Box 配置；这会影响车企业务，本次未做，也不作为语音项目的前置依赖。
- “没续费仍能上网”的准确解释是：CID 2 仍激活且部分目的地仍被允许；它不能推出“所有流量免费”，也不能推出“语音走车厂通道”。
- 语音上行走 `usb0` 时必须做三层兜底：长连接复用（避免每次 250ms TLS）、连接失败重试、域名/IP 备选。单次连接成功不代表下一次能连。
- 不要规划任何依赖这条通道的大流量业务。准入按 IP/节点动态判定，今天通的 IP 明天可能不通。
