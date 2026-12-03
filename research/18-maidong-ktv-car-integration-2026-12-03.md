# 18 — maidong-ktv 车载 KTV 调研 + 自建语音接入方案（2026-12-03）

## 目标

在自己车上实现 KTV,并把已跑通的 voiceassist 语音链路接进去,做到「说歌名 → 直接点播 → 唱」。

## 一、项目定位与来源

| 仓库 | Star | 说明 |
|---|---|---|
| `jimi10000/maidong-ktv` | 16 | **车载版**,明确适配哪吒 L / 高通 8155(和我们车机同平台),27 天前更新 |
| `ktv668899/maidong-ktv` | 313 | 上游 TV 版原版 |
| `coolwuzizai/maidong-ktv` | 318 | Gitee `yangyachao-X/maidong-ktv` 的 GitHub 镜像 |
| `Mrtangji/maidong-ktv` | 45 | 独立服务端(LX 沙箱音源 + NAS 曲库 + Docker) |

选用:**jimi10000 车载版**。理由:同为哪吒 L/8155,其 README 里踩过的坑(蓝牙麦 HFP/SCO 不可用、largeHeap 加重 LMK、内存紧张)就是我们车机要面对的。

## 二、源码架构(45 个 Kotlin 文件)

```
app/src/main/java/com/fenghuolun/ktv/
├── MainActivity.kt              465KB 单体主界面(含全部点歌/播放/远程 API 实现)
├── KtvApplication.kt             应用初始化
├── LocalRemoteServer.kt          轻量 HTTP 服务(8765-8775),手机点歌 + 我方语音接入点
├── MicStreamServer.kt            手机话筒 PCM 接收(8780-8799),自带 apiToken
├── HttpsMicServer.kt             HTTPS 话筒(8890-8899,自签名证书)
├── SongApiClient.kt              歌曲 URL 获取,通过 KtvJsBridge 调 Gitee JS 热更新
├── KtvJsBridge.kt                隐藏 WebView + JS 桥(@JavascriptInterface)
├── CatalogClient.kt              曲库清单同步
├── MuseDatabase.kt / MuseDbSync  曲库 SQLite + 同步
├── SongLibrary.kt / Song.kt      本地曲库
├── SongOkDownloadManager.kt      分片下载/断点续传
├── TsDecryptor.kt                加密 .ts 解密
├── player/KtvVideoView.kt        IJK 播放器封装
├── player/PlayerControllerView   播放控制 UI
├── player/VocalSwitchHelper.kt   原唱/伴唱切换
├── VocalScorer.kt                真人评分
├── KtvStore.kt                   状态持久化(JSON)
└── NezhaPermissionHelper.kt      哪吒车机权限适配
```

**关键设计决策(可直接借鉴)**:
- `compileSdk 35 / minSdk 21 / targetSdk 25` — 故意压低 targetSdk 规避运行时权限麻烦
- `abiFilters armeabi-v7a, arm64-v8a`,自带完整 IJK SO 集(禁止跨集混用)
- **禁止加 `largeHeap`**:哪吒 L/8155 内存紧张,抬 Dalvik 上限到 512MB 只会加重 LMK,连累车机其他服务
- JS 热更新:`assets/mobile/ktv_api.js` 带 `KTV_BRIDGE_API: 2` 标记,远端脚本必须通过兼容校验才覆盖内置版
- 蓝牙麦(HFP/SCO)在 v1.2.8 已**拆除**——哪吒 L 上无法稳定送人声。正路是手机话筒 HTTPS PCM 或有线麦

## 三、现成的外部控制 API(最重要发现)

`LocalRemoteServer` 监听 `8765-8775` 端口,已实现完整 HTTP API。手机点歌就是调它——我们可以直接复用,不用改 KTV 源码。

### 路由表(`MainActivity.remoteApi`)

| 方法 | 路径 | 作用 |
|---|---|---|
| GET | `/api/v1/state` | 当前歌曲 / 下一首 / 队列长度 / 播放状态 / 音量 |
| GET | `/api/v1/songs?q=<关键词>&type=song\|singer&page=1&pageSize=20` | 搜索曲库 |
| GET | `/api/v1/hot` | 热门歌曲 |
| GET | `/api/v1/queue` | 已点队列 |
| POST | `/api/v1/queue` | **点歌**(body 为 JSON,含 song) |
| POST | `/api/v1/player/actions` | **播放控制**(action: next/pause/replay/vocal/...) |
| PATCH | `/api/v1/player/audio` | 音量/音调/混响 |
| PATCH/DELETE | `/api/v1/queue/{id}` | 队列编辑 |
| GET | `/api/v1/logs?n=300` | 运行日志(排查用) |

另有 `Callback` 层的老接口(`search`/`order`/`command`)供手机端 JS 使用:
- `command` 支持:`next`、`pause`、`replay`、`vocal?mode=original`、`singmode`、`channel`、`light`、`marquee`、`broadcast`、`status`、`clear_queue`、`remove_queue`

### 鉴权

`MicStreamServer.apiToken` 是运行时随机 UUID。机制:
1. 受保护路径 `/api/v1/*` 必须带 `?token=<t>` 或 `X-Ktv-Token: <t>`
2. **但 401 响应会回传当前 token**:`{"ok":false,"code":"UNAUTHORIZED","token":"..."}`
3. 所以外部调用方可以:先裸请求 → 收 401 → 取 token → 带 token 重试。无需读文件/反编译

### 网络限制

`LocalRemoteServer.start(address)` 要求 `isPrivateIpv4(address)`,即只绑私有 IP,且校验请求来源 `isPrivateAddress(remote)`。**车机实测满足**:

```
eth0   192.168.1.3/24
wlan0  10.218.36.197/24
usb0   192.168.225.31/24
```

我们的 voiceassist 跑在同一台车机上,走 `127.0.0.1` 或上述任一私有 IP 都能通。

## 四、与原车语音接口的对应关系

从 17 号文档提取的 545 个 `Command://` 接口里,KTV 相关的有:

| 原车 Command | 我方 KTV 实现 |
|---|---|
| `Tencent.Music.Play` / `PlayAlbum` / `PlayFavorite` | `POST /api/v1/queue` |
| `Tencent.Music.OpenLyrics` / `CloseLyrics` | KTV 本身的歌词渲染 |
| `Tencent.GlobalCtrl.*` 音量控制 | `PATCH /api/v1/player/audio` |
| `Tencent.Music.Close` | `POST /api/v1/player/actions` → pause/stop |

**结论**:原车语音的「音乐」域接口可以直接映射到 KTV HTTP API。我们不需要去破解 `Command://` 的鉴权,走 KTV 自己的 HTTP 服务更干净。

## 五、推荐集成方案(三层)

### 第 1 层:部署 KTV

1. 从 `jimi10000/maidong-ktv` 签出源码(仓库 24MB,但 Gradle 依赖多,建议直接下载 Release APK)
2. 车机安装 `com.fenghuolun.ktv`(targetSdk 25,Android 9 兼容没问题)
3. 启动后确认 `LocalRemoteServer` 起来:车机上看 `ss -ltnp | grep 8765` 或 App 内「服务状态」页
4. 曲库:走 Gitee 分片下载 + 本地 U 盘扫描

### 第 2 层:voiceassist 增加 KTV 意图

在 `CarControl.handle()` / `handleMore()` 里加「KTV 域」:

```
用户说「我要唱 K」/「打开 KTV」  → am start com.fenghuolun.ktv/.MainActivity
用户说「点一首<歌名>」           → POST /api/v1/queue (先 GET /api/v1/songs?q= 确认)
用户说「下一首」                 → POST /api/v1/player/actions {"action":"next"}
用户说「暂停」                   → POST /api/v1/player/actions {"action":"pause"}
用户说「原唱」/「伴唱」          → POST /api/v1/player/actions {"action":"vocal","mode":"original"}
用户说「音量调大」               → PATCH /api/v1/player/audio
```

串接流程:
- ASR(硅基流动 SenseVoiceSmall)→ 文本
- Chat 意图判定:命中 KTV 关键词 → 调 KTV HTTP API;否则走原车控 / 问答
- TTS 回读:「已为你点播《歌名》」(复用现有 CosyVoice2 通道)

### 第 3 层:话筒

按项目实测结论直接走手机话筒:
- 手机浏览器打开 `https://<车机IP>:8890/mic.html`(自签名证书,手机需信任)
- 或走 HTTP `http://<车机IP>:8765/mobile`
- 蓝牙麦方案已验证不可用,别走回头路

## 六、待验证项

1. **KTV APK 在车机能否正常安装/启动** — 还没实测,下一步
2. **LocalRemoteServer 在车机实际绑定哪个 IP** — 有 eth0/wlan0/usb0 三个候选,需实测
3. **token 自愈机制是否可用** — 401 → 取 token → 重试,要写脚本验证
4. **曲库下载源是否可达** — Gitee 域名在车机网络下能否通,待 net_probe
5. **KTV 播放时 voiceassist 的 KWS/麦克风是否冲突** — 唱歌时绝不能误唤醒,当前已默认关 KWS,正合适
6. **音频焦点竞争** — KTV 播歌时 TTS 回读会抢焦点,需测

## 七、风险与取舍

- **开源协议**:车载版 README 明确「禁止任何形式的营利性使用、打包售卖、硬件预装、收费技术支持或商业运营」。个人车上自用属于 Its own use,但别分发。
- **曲库来源**:JS 热更新脚本从 Gitee 拉真实歌曲 URL,合规性自己把握;我们只研究技术链路。
- **单体 MainActivity 465KB**:改源码成本高,优先通过 HTTP API 集成,不动 KTV 源码。
- **内存**:KTV + voiceassist + 原车 4 套语音进程共存,8155 内存压力大。建议按之前的 `stock_voice.sh` 关掉不需要的原车语音进程。
