# iCAR03 车机研究

> 奇瑞 iCAR 03 车机（SA8155 / Android 9 / kernel 4.14.156-perf）的逆向与扩展研究归档。

## 定位

本仓库**只放研究文档与结论**，与具体业务项目分离：

> 车机 IP、adb 端口、个人路径均已脱敏为 `[device-ip]` / 相对路径。复现时请替换为自车地址。

| 仓库 | 内容 |
|---|---|
| [`deku772/icar03-research`](https://github.com/deku772/icar03-research)（本仓库） | 车机 Root、语音系统、投屏、逆向分析的研究文档 |
| [`deku772/Icar03`](https://github.com/deku772/Icar03) | iCAR03 歌词 App（车机端 + 手机端） |
| [`deku772/icar03-hotspot`](https://github.com/deku772/icar03-hotspot) | 热点控制 App 与配套逆向 |
| `MiAuto`（Gitee） | 自研 CarPlay/ICCOA 投屏 App |

## 研究索引

| 文档 | 主题 |
|---|---|
| [01 — Root 与语音系统研究（2026-11-29）](research/01-root-and-voice-2026-11-29.md) | 投屏绿条根因与修复、Root 可行性（内核 config / CVE 评估矩阵 / 备份）、语音进程拓扑与内存、自研轻量语音方案 |
| [02 — 第三方应用生态分析](research/02-third-party-app-ecosystem.md) | 车机第三方 App 生态 |
| [03 — ICCOA demo 理念移植到 MiAuto（2026-11-18）](research/03-iccoa-to-miauto-2026-11-18.md) | 社区 CarLink APK 分析与投屏适配 |
| [04 — ICCOA 投屏卡顿厂商反馈](research/04-iccoa-lag-vendor-feedback.md) | 投屏卡顿问题与厂商沟通记录 |
| [05 — Root 实操侦察：dmesg 绕过 KASLR（2026-11-29）](research/05-root-exploit-recon-2026-11-29.md) | 实机地址泄露原语、内核配置、CVE 候选、备份状态；**结论已被 08 取代**（未走通） |
| [06 — 歌词获取、质量准入与车机呈现实践（2026-11-29）](research/06-lyrics-resolution-and-rendering-2026-11-29.md) | MediaSession、逐字优先、候选 proof、渐进升级、地图/壁纸呈现和帧调度 |
| [07 — Android 9/11 全屏与窗口边界兼容验证（2026-11-29）](research/07-fullscreen-window-boundary-compatibility-2026-11-29.md) | 窗口请求、任务边界、Insets、View、Surface、native 视口和稳定采样 |
| [08 — Root 已获取：厂商 telnetd 后门（2026-11-29）](research/08-root-obtained-vendor-telnetd-2026-11-29.md) | `/vendor/bin/mount_nfs.sh` 无条件起免认证 root telnetd、su 桥接客户端、分区图谱、恢复能力实测 |
| [09 — /vendor 块级只读实测与开机自启加固（2026-11-29）](research/09-vendor-block-readonly-and-boot-harden-2026-11-29.md) | `vdc ro=1` 导致改 vendor 不可行（写入 EIO、介质未损）、持久化方案选型、`BOOT_COMPLETED` 加固 App 与实机验收 |
| [10 — root / 语音开关并入热点控制 App v1.4（2026-11-29）](research/10-root-voice-toggle-in-app-2026-11-29.md) | App 侧 Socket 走 telnetd 跑 root 命令、root 两档 iptables（uid 豁免 + v4/v6 外部封堵）、语音 disable 的真实生效时机、开机重放与自救通道 |
| [11 — 自建语音助手方案与云端链路复核（2026-11-30）](research/11-voice-rebuild-2026-11-30/README.md) | 6 篇文档：基线约束、模型矩阵、音频通路判定树、延迟预算、技术结论交接、**无 Wi-Fi 蜂窝出口与多 APN 实测** |
| [12 — 参考项目 home-mate 的端侧语音架构（2026-11-30）](research/12-voice-reference-home-mate-2026-11-30.md) | KWS/VAD/AEC 端侧、ASR/TTS 云端的实测取舍、唤醒切片与 1.6s 环形缓冲、三维修辞建模、AGPL 边界 |
| [13 — 借用厂商 APN 跑娱乐流量（2026-11-30）](research/13-cellular-apn-borrowing-2026-11-30.md) | 受控短断定论 `usb0` = CID 2 `CMIOT`、CID 1/2/3/8 全部激活、准入按 IP 动态判定、`requestNetwork`/`ip rule` 分流、代价 6 条 |
| [14 — P0 实测：录音通路与云服务可达性（2026-12-01）](research/14-p0-mic-and-cloud-reachability-2026-12-01.md) | **可行性门已过**：`AudioRecord` 采到非静音 PCM（peak 186 / RMS 22）、云服务按目的地址的准入矩阵、13KB 探针 APK 完整构建链 |
| [15 — P0 闭环：车上真实指令 ASR 端到端跑通（2026-12-02）](research/15-p0-closed-loop-asr-2026-12-02.md) | **闭环完成**：micprobe v2 可控录音、`usb0` 上火山 WSS 101 握手、**DNS 坏 IP 剔除**（6 个 A 记录 2 个坏）、"打开空调调到24度" 精准转写；SNI 保持域名避免 403 |

## 核心结论速览

### 设备基线
- ADB：`[device-ip]:5555`（`ro.adb.secure=0`）
- 内核：`4.14.156-perf`，SPL `2021-10-05`
- SELinux **Permissive**、Seccomp **0**、`/proc/config.gz` 可读
- QNX Hypervisor guest，virtio_blk，无 boot/system 裸块节点

### Root（已获取，无需内核漏洞）
- **结论**：`/vendor/bin/mount_nfs.sh` 里写着 `busybox telnetd -l /system/bin/sh`，init 以 root 无条件执行 → 免认证 root shell，开机自启。详见 [08](research/08-root-obtained-vendor-telnetd-2026-11-29.md)
- 实机：`uid=0(root)` / `u:r:qti_init_shell:s0` / `CapEff=0x3fffffffff`（完整）
- 交付：`/oemdata/xbin/su`（telnetd 桥接客户端），不依赖 adb forward，重启不丢；工具见 [`root/`](root/)
- **未改动 `/system`、`/vendor`、boot**；setuid 路线不可用（Android 清零 caps → `setuid(0)` EPERM）
- **`/system`、`/vendor` 在块层只读**（`vda/vdc ro=1`），`remount,rw` 看似成功但写入一律 `EIO`，物理上改不了 → 详见 [09](research/09-vendor-block-readonly-and-boot-harden-2026-11-29.md)
- **开机自动封锁 23 端口**：`BOOT_COMPLETED` 加固 App，重启后 `uptime=45s` 自动加 iptables 规则，外部 `TimeoutError`；源码见 [`root/app/`](root/app/)
- 恢复能力：`skip_initramfs=1` + `root=/dev/vda`，guest 内无 recovery/fastboot/initramfs → **整卷备份存在但无写回通路**，成砖只能走 QNX 宿主或 EDL
- 以下是本条突破之前的 CVE 路线，仅作否证背景保留：
  - 排除：CVE-2019-2215、CVE-2020-0041、CVE-2021-22555（`CONFIG_USER_NS` 未编译）
  - 候选：**CVE-2023-21255**（binder UAF，4.14.156 命中，需移植 ARM64 exp）
  - 地址泄露已实测打通（`dmesg_restrict=0`），受阻于缺同版本 `vmlinux` / `System.map`

### 语音
- **现役语音包是 `com.tencent.wecarflow 3.2.1.174`（位于 `/data/app`），旧 `com.tencent.supercar` 已 `disable-user`。** 详见 [11](research/11-voice-rebuild-2026-11-30/README.md)
- 旧 `com.tencent.supercar:speechserver` PSS 413MB / Native Heap 289MB，开机常驻
- `android:persistent="true"` + 无条件 `preloadEngineData()` → 定时 kill 无效
- **已实测停用**：`pm disable-user` 两个包后 PSS 453MB → 62MB（释放 ~392MB）；进程仍被 AMS 拉起但引擎不再加载，`enabled=3` 重启后持久
- **架构真相**：ASR/NLU 在云端，端侧只做音频前端（`libfm1388*` DSP 通路）+ 上传；TTS 是 `larklite` 本地模型 + 在线混合，不是全云
- **蜂窝不在 Android 里**：无 `rmnet*` / `phone` / `telephony.registry` / APN Provider；模块是 Neoway（`2949:7252`，`cdc_ether`）暴露的 `usb0`，Android 里表现为 `TRANSPORT_ETHERNET`
- **多 APN 同时激活**：`CMIOT` / `CMIOTQRSYC.AH` 两个车企 APN（CID 1、3）+ 通用 `CMIOT`（CID 2）+ IMS；**受控短断实验确认 Android `usb0` 走 CID 2 通用物联网通道，不是车厂通道**，详见 [13](research/13-cellular-apn-borrowing-2026-11-30.md)
- **无 Wi-Fi 时部分公网可用，但准入不稳定**：ICMP 0% 丢包、RTT 27–44ms；HTTPS 按解析 IP 动态放行，同一域名几十秒内可从 200 变超时；单次 TLS 建连约 250ms；无可用大对象 → 带宽不可测，不适合流媒体
- 方向盘按键走隐式广播 `VOICE_BUTTON_FROM_SPEECH_AGENT_ACTION`，第三方 App 可接收
- 替代方案：sherpa-onnx + Zipformer int8 + Silero VAD + KWS，按键触发才加载模型，平时近 0 占用

### 投屏绿条
- 根因：`#009688`（MiAuto `brand_teal`）被 Android 9 派生为 `statusBarColor`，DISPLAY_OVERLAY 高 z 序压不住
- 修复：投屏页独立 `ProjectionTheme` + 透明 system bar，v0.2.9.5 已交付

## 参与研究

欢迎 Issue 讨论 / PR 补充实测数据。提交前请确认：

1. 所有结论标注实机证据（命令输出 / 截图 / 反编译路径）
2. 涉及内核利用的内容注明内核版本与 SPL
3. 不上传个人密钥、车辆 VIN、账号凭据等敏感信息

## 许可

文档采用 [CC BY-NC-SA 4.0](LICENSE)（署名-非商业-相同方式共享）。
