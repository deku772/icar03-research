# 14 — P0 实测：第三方 App 录音通路 + 云服务经 T-Box 的可达性

> 2026-12-01 上午，实机 `[device-ip]:5555`（Wi-Fi `AndroidAP` 手机热点，`wlan0` = `[device-ip]`，`usb0` = [tbox-ip]/24，网关 [tbox-gw]）。
> 这两项是「语音能不能换」的全部前置条件，其余都是工程量。

## 0. 结论

1. **麦克风通路可用。【实测】** 自建探针 APK 用 `AudioRecord` 16kHz/单声道 采到非静音 PCM，`VOICE_RECOGNITION` 与 `MIC` 两个 source 都成功，无权限或策略拦截。
2. **但电平很低。** `VOICE_RECOGNITION` 7.5s：peak 186、RMS 22（约 −63 dBFS）；`MIC` 4.5s：peak 101、RMS 23。频谱能量集中在 <300 Hz，1–3 kHz 仍有明显成分 → 是真实环境声，不是静音、不是零填充、不是固定模板。
3. **云服务经 `usb0` 不是全通，是按目的地址通。** 阿里 `nls-gateway` 200、`dashscope` 404、百度 `vop` 404、字节 `openspeech` 404（404 = TLS 与 HTTP 都通，只是路径不存在）；而 `api.siliconflow.cn`、`api.deepseek.com`、`api.moonshot.cn`、`www.volcengine.com` 一律 RST。结合 [13](13-cellular-apn-borrowing-2026-11-30.md) 的短断实验（`usb0` = CID 2 通用 `CMIOT`，非车企通道），可确认这是通用物联网 APN 的**目的地址准入策略**。
4. **不是 TLS/SNI 问题。** `http://api.siliconflow.cn/`（80 端口）同样被 RST，说明拦截发生在目的地址级，与加密无关。
5. 因此云 ASR/TTS 必须选**该 APN 可达**的服务商：阿里云百炼、百度、火山 `openspeech` 可用；硅基流动、DeepSeek 经蜂窝不可用（Wi-Fi 下正常）。

## 1. 网络基线

| 接口 | 地址 | 备注 |
|---|---|---|
| `wlan0` | `[device-ip]/24` | 手机热点 `AndroidAP`，默认网络 |
| `usb0` | [tbox-ip]/24 | Neoway 模块，网关 `[tbox-gw]`，独立路由表 `usb0` |
| `eth0` | [qnx-ip] | 车内 QNX 网段，无公网默认路由 |

`ip route show table all` 里 `usb0` 有独立 default 路由，Android 侧走策略路由选表，因此 `curl --interface usb0` 能强制指定出口。

## 2. 云服务可达性矩阵（`curl --interface usb0`）

| 域名 | usb0 | wlan0 | 判断 |
|---|---|---|---|
| `nls-gateway-cn-shanghai.aliyuncs.com` | **200** | — | 阿里语音网关可用 |
| `dashscope.aliyuncs.com` | 404 | — | 通（百炼 ASR/TTS 入口） |
| `vop.baidu.com` | 404 | — | 通（百度短语音识别） |
| `openspeech.bytedance.com` | 404 | — | 通（火山语音） |
| `api.siliconflow.cn` | **RST** | 401 | 蜂窝不可用 |
| `api.deepseek.com` | **RST** | 401 | 蜂窝不可用 |
| `api.moonshot.cn` | **RST** | — | 蜂窝不可用 |
| `www.volcengine.com` | **RST** | — | 蜂窝不可用（但 `openspeech` 子域可通） |
| `www.baidu.com` | 200 | 200 | 对照，通 |

同族域名一个通一个不通（`openspeech.bytedance.com` 通 / `www.volcengine.com` 不通），加上 80 端口同样 RST，基本排除 SNI 过滤，指向 **APN 侧的目的网段路由策略**：部分云厂商网段在该 APN 上无回程或被中间设备丢弃。

工程含义：**不要把云 ASR 供应商写死成硅基流动。** 至少要能配置 base_url，并且启动时做一次连通性探测（`/v1/models` 或等价端点），失败自动切备用。

## 3. 麦克风实测

### 3.1 方法

系统里没有可用的录音 CLI（`tinycap` 存在但 `pcmC0D0c` 被 AudioFlinger 占用 → `Device or resource busy`），所以直接写了一个 13KB 的探针 APK。

构建链（无 Android Studio，全部用命令行，工具已落盘 `tools/sdk/`）：

```bash
# 1 编译
javac -source 8 -target 8 -bootclasspath tools/sdk/android-9/android.jar \
      -d build/classes src/com/icar03/micprobe/MainActivity.java
# 2 dex
java -cp tools/sdk/android-9/lib/d8.jar com.android.tools.r8.D8 \
     --lib tools/sdk/android-9/android.jar --min-api 21 --output build build/classes/**/*.class
# 3 链接（无资源，只要 binary manifest）
tools/sdk/android-9/aapt2.exe link -o build/base.apk -I tools/sdk/android-9/android.jar \
     --manifest AndroidManifest.xml --min-sdk-version 21 --target-sdk-version 28
# 4 塞 dex → 对齐 → 签名
tools/sdk/android-9/zipalign.exe -f 4 build/unsigned.apk build/aligned.apk
java -jar tools/sdk/android-9/lib/apksigner.jar sign --ks build/test.ks --out build/micprobe.apk build/aligned.apk
# 5 装 + 授权
adb install -r build/micprobe.apk
adb shell pm grant com.icar03.micprobe android.permission.RECORD_AUDIO
```

源码：`tools/micprobe/`（`MainActivity.java` + `AndroidManifest.xml`）。

### 3.2 结果

| source | 时长 | samples | peak | RMS | 折算 dBFS |
|---|---|---|---|---|---|
| `VOICE_RECOGNITION` | 7.5s | 120,000 | 186 | 22 | ≈ −63 |
| `MIC` | 4.5s | 72,000 | 101 | 23 | ≈ −63 |

频段能量（相对值，1s 窗）：

| 频段 | VR 第 0 秒 | VR 第 2 秒 | MIC 第 0 秒 |
|---|---|---|---|
| <150 Hz | 9608 | 9180 | 7060 |
| 150–300 Hz | 5894 | 5045 | 6160 |
| 300–1k | 4177 | 3658 | 3537 |
| 1k–3k | 1961 | 1374 | 1383 |
| 3k–6k | 558 | 423 | 505 |
| >6k | 345 | 262 | 326 |

判定依据：

- `nonzero 98.2%` → 不是零填充或门控静音；
- 每秒 RMS 在 20–27 间波动、两次采集频谱不同 → 实时环境声，不是固定信号；
- 能量随频率单调下降、<300 Hz 占优 → 安静车厢的空调/路噪底噪，符合“麦克风真在工作但增益低”的画像。

### 3.3 结论与后续

- **可行性门已过。** 第三方 App 能拿到麦克风 PCM，不需要 root，不需要系统签名。
- **必须先解决增益。** −63 dBFS 直接送 ASR 会 CER 爆炸。三条路：软件增益（×10～×30）+ 限幅；改用 `VOICE_COMMUNICATION`（走 AEC/NS/AGC 链）；或 root 后用 `tinymix` 抬 ADC/AMIC 增益。推荐软件 AGC 打底，因为不依赖机型寄存器。
- 采集栈：`AudioRecord` + 16 kHz/16 bit/mono，`primary input` → `Built-In Mic` 在 `audio_policy_configuration.xml` 里有正式声明，8k–48k 单/双声道均支持。

## 4. 对方案的影响

| 原假设 | 实测后的调整 |
|---|---|
| 第三方能否拿到麦克风是唯一可行性风险 | **已排除**，改为“电平与 AEC 质量”是主要风险 |
| 云端 ASR 供应商可任选 | 必须选该 APN 可达的：阿里/百度/火山；硅基流动仅 Wi-Fi 可用 |
| 停费后车机无网 | 不成立，`usb0` 公网可用，仅部分网段被策略阻断 |
| 语音上行需要 Wi-Fi | 不需要，`requestNetwork(TRANSPORT_ETHERNET)` 或 `curl --interface usb0` 即可 |

下一步只剩两件：**AEC 参考信号能否拿到**（播放流回环，决定播报中能否打断）、**语音云域名连通性探测 + 备用切换**（工程实现）。
