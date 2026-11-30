# 13 — 借用厂商 APN 跑娱乐流量：可行性、判据与代价

> 2026-11-30。承接 [05 — 无 Wi-Fi 出口、双 APN 与语音云链路](11-voice-rebuild-2026-11-30/05-network-and-cloud-path.md) 的实测。
> 证据等级：【实测】设备返回；【静态】APK/配置；【推断】待验证。

## 0. 结论

1. **Android 没有 APN 可选项。** 无 `phone` / `telephony.registry` / `carriers` provider，只有一块 `usb0`（Ethernet transport）。模块内部 CID 2/3/8 全激活。
2. **"能不能借"不是开关问题。** Android 出去的每个包已经走模块当前默认 PDP，且【实测】该 PDP 具备公网能力（ICMP / DNS / `https://www.baidu.com` = 200）。
3. **真正未知的是借的是哪条**：CID 2 `CMIOT`（通用物联网）、CID 3 `CMIOTQRSYC.AH`（车企定制），还是按目的地址分流。
4. **判据唯一可靠的方法是逐条掉 PDP 做对照**（§2），没有第二条路——Android 侧看不到模块内部路由。
5. **落地手段在 Android 选路，不在 APN**：`requestNetwork(TRANSPORT_ETHERNET)` + `bindProcessToNetwork`，或 root 下 `ip rule` 按 UID 分流。
6. **不建议把大流量整体搬过去**：目的地址策略（腾讯节点 TLS 无响应的实例）、物联网非定向流量限速、计费与告警归属不明，三条都成立。只借语音上行这类"小而关键"的流。

## 1. 三种情况

| 情况 | 现象 | 含义 |
|---|---|---|
| A. `usb0` 绑 CID 2 | 娱乐套餐停了但物联网卡通道还在 | 借的是通用物联网 APN，与车厂无关；运营商侧对非定向流量通常限速或按量计费 |
| B. `usb0` 绑 CID 3 | 车控/语音/娱乐全走这一条 | 真·借车厂通道，流量记在车厂账上 |
| C. 模块按目的地址分流 | 有的域名走 2、有的走 3 | 最可能。正好解释"百度 200，`112.53.1.213:443` TCP 通但 TLS 无响应" |

C 概率最高：车企定制 APN 通常下发企业白名单 + 私有核心网，非白名单目的地址会被丢弃或黑洞。

## 2. 定论实验（约 10 分钟，可逆）

思路：逐条 deactivate PDP，看 `usb0` 是否还通。哪条掉了它就不通，说明走的哪条。

```bash
# 0. 基线
/system/bin/curl -s --interface usb0 https://myip.ipip.net
/system/bin/curl -s --interface usb0 https://qifu-api.baidubce.com/ip/local/geo/v1/district

# 1. 当前 PDP 状态
printf 'AT+CGACT?\rAT+CGCONTRDP=2\rAT+CGCONTRDP=3\r' | /vendor/bin/busybox microcom -t 2500 /dev/ttyACM1

# 2. 掉 CID2，立刻复测
printf 'AT+CGACT=0,2\r' | /vendor/bin/busybox microcom -t 5000 /dev/ttyACM1
/system/bin/curl -s --interface usb0 --connect-timeout 5 https://www.baidu.com/ -o /dev/null -w '%{http_code}\n'
/system/bin/ping -I usb0 -c 3 223.5.5.5

# 3. 恢复 CID2，单独掉 CID3 重测
printf 'AT+CGACT=1,2\r' | /vendor/bin/busybox microcom -t 5000 /dev/ttyACM1
printf 'AT+CGACT=0,3\r' | /vendor/bin/busybox microcom -t 5000 /dev/ttyACM1
/system/bin/curl -s --interface usb0 --connect-timeout 5 https://www.baidu.com/ -o /dev/null -w '%{http_code}\n'

# 4. 无论如何恢复
printf 'AT+CGACT=1,3\r' | /vendor/bin/busybox microcom -t 5000 /dev/ttyACM1
printf 'AT+CGACT?\r' | /vendor/bin/busybox microcom -t 2500 /dev/ttyACM1
```

判读矩阵：

| 掉 CID2 后 | 掉 CID3 后 | 结论 |
|---|---|---|
| 断 | 通 | `usb0` = CID2，借的是通用物联网 APN |
| 通 | 断 | `usb0` = CID3，真借车厂通道 |
| 都通 | 都通 | 模块有 fallback，两条都能承载 → 可主动指定 |
| 都断 | 都断 | 走的是别的 CID 或 IPv6，需再查 |

**风险**：掉 PDP 可能让 T-Box 远控/上报断几分钟；`CGACT=1` 可恢复，模块无响应时整车断电重启。避开 OTA 推送时段。

## 3. 确认之后怎么让娱乐流量走它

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

## 4. 借用的真实代价

1. **不是全公网**：`112.53.1.213:443` TCP 通、TLS 无响应说明这条链路有目的地址/SNI 策略。表现为"某些 App 一直转圈"。
2. **可能被限速**：物联网非定向流量常被压到几百 kbps～2Mbps。先做吞吐实测再决定放什么业务。
3. **计费归属不明**：走车厂 APN 记车厂账，长期大流量可能触发车厂告警或远程策略变更；走 CMIOT 可能产生运营商侧欠费停机。
4. **别把车控和娱乐混在一条流上**：若 `usb0` 就是车控那条，大流量可能影响 T-Box 心跳。这种情况应改为"娱乐走 Wi-Fi/热点，只有语音上行走 `usb0`"。

## 5. 对本项目的结论

- 语音上行（ASR 音频）**必须**走 `usb0`，否则无 Wi-Fi 时语音不可用；用路线一即可，不需要 root。
- 大流量业务不整体迁移，理由见 §4。
- 若实验证明 `usb0` = CID 3，则"停费后语音仍可用"完全解释得通：语音根本没走用户套餐。
