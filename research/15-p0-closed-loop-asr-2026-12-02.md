# 15 — P0 闭环：车上真实指令 ASR 端到端跑通（2026-12-02）

## 结论

**自建语音的关键可行性门全部通过。** 在车上用第三方 App 采集 PCM，经 `usb0`（蜂窝出口）连火山豆包实时 ASR，把说的指令逐字转成文本。全程不需要 root、不需要 Wi-Fi、不占用户 SIM 套餐。

实测识别结果：

```
输入（人声）: 打开空调，调到24度
ASR 输出:     打开空调，调到24度。
```

## 设备与环境

| 项 | 值 |
|---|---|
| 车机 | `S56_HQX` / Android 9 / root 可用 |
| ADB | `[device-ip]:5555`（当晚 IP，会变） |
| 网络 | `usb0` [tbox-ip]，`ping 223.5.5.5` 34ms |
| Wi-Fi | 连着热点 `AndroidAP`，但本次关键链路走 `usb0` |
| 云端 | 火山豆包实时语音识别 2.0 `seed-asr-realtime-2.0` |

## 实测步骤与证据

### 1. 可控录音探针（micprobe v2）

旧版启动即定时录 4~6 秒，无法确认录到的是不是目标语音。v2 改为：

- UI 两个按钮：**开始录音 / 停止录音**，实时显示 peak/rms
- ADB 广播控制：`am broadcast -a com.icar03.micprobe.START|STOP`
- 输出固定 `live.pcm`（16k/16bit/mono）

APK 与源码：`tools/micprobe/v2/micprobe-v2.apk`（本仓库不含二进制，构建链见 [14](14-p0-mic-and-cloud-reachability-2026-12-01.md)）。

录音电平对比：

| 录音 | RMS | Peak | 说明 |
|---|---|---|---|
| 旧探针（`vr.pcm`/`mic.pcm`） | 22 | 186 | ≈−63dBFS，底噪为主 |
| v2 首次（聊天声） | 51 | 908 | 明显语音活动 |
| v2 指令 | 187 | 2368 | 高质量，识别精准 |

**结论：电平不是障碍。** 之前担心的 −63dBFS 是录音时机问题（没人对着麦说话），不是硬件增益锁死。

### 2. 云服务可达性 + WebSocket 握手

之前只测过 HTTPS 404，本次首次验证 WSS 升级：

```
HTTP/1.1 101 Switching Protocols
Upgrade: websocket
Sec-Websocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=
```

`usb0` 到 `openspeech.bytedance.com` 的 WebSocket 通道可用。

### 3. DNS 坏 IP：本次最大的坑

`openspeech.bytedance.com` 在同一次解析里返回 6 个 A 记录，其中 **2 个是坏的**：

| IP | usb0 TLS |
|---|---|
| `117.177.134.124` | ✓ |
| `117.177.71.16` | ✓ |
| `36.170.92.122` | ✓ |
| `117.177.134.127` | ✓ |
| `112.19.1.92` | ✗ `SSL_ERROR_SYSCALL` |
| `112.19.1.93` | ✗ `SSL_ERROR_SYSCALL` |

系统 DNS 轮到坏 IP 就整条链路失败，且现象是随机的。第一次测试 HTTPS 失败、换 IP 后成功，就是这个问题。

**修复方案（已落地到验证脚本）**：启动时解析所有 A 记录，逐条做真实 TLS 握手探测，选通的节点连接；SNI/Host 必须保持域名，否则服务端返回 403。

```python
# 错误做法：URL 里写 IP -> SNI 变成 IP -> 403
# 正确做法：URL 用域名，自己建 socket 连选定的 IP
raw = socket.create_connection((ip, 443))
sock = ssl.create_default_context().wrap_socket(raw, server_hostname="openspeech.bytedance.com")
websocket.create_connection("wss://openspeech.bytedance.com/api/v3/speech-to-text/realtime", socket=sock)
```

脚本：`tools/volc_asr_test.py`（`D:/projects/03-voice`），支持：

- 自动 TLS 探测剔除坏节点
- `VOLC_HOST_IP` 手动指定
- `VOLC_PROXY` 仅 PC 科学上网用，车机不要设
- key 只读环境变量，不落盘

### 4. 端到端识别

命令：

```bash
VOLC_API_KEY=<key> python tools/volc_asr_test.py research/cmd.pcm 1
```

输出（gain=1，无需放大）：

```
WS connected
session.created
vad: speech_started / speech_stopped
FINAL: 打开空调，调到24度。
RESULT: 打开空调，调到24度。
```

之前两段聊天录音也被完整准确转写（含四川话方言），说明模型对车内环境音和口音都有余量。

## 对整体方案的影响

1. **ASR 选型确定**：火山豆包实时 2.0，`usb0` 可达、中文准确、有免费额度。替代原厂腾讯 ASR 无技术障碍。
2. **车控不动**：原厂 wecarflow 继续负责车控，自建 App 只做识别增量，两者并行。
3. **剩余工程项**：
   - 把 Python 验证脚本移植成 Android 端 KWS→VAD→流式 ASR 的常驻服务
   - 车机侧实现同样的 DNS 选 IP 逻辑（HTTPDNS 或预置 IP 列表 + TLS 探测）
   - AEC 参考信号（决定播报中能否打断）
   - APP 保活与开机自启
4. **不需要**：额外流量套餐、root、系统签名、Wi-Fi、PC 代理。

## 风险提示

- 脚本里的 API key 曾明文出现在对话里，上线前务必去火山控制台重新生成。
- 车机 IP 会变（`[device-ip-old1]` → `[device-ip-old2]` → `[device-ip]`），实测前先确认。
- 火山免费试用额度有效期半年，用量按每天 40 次 ×4 秒约能用一年多，但要注意到期时间。
