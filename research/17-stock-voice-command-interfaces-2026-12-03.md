# 17 — 原车语音指令接口提取 + 自建语音成果归档（2026-12-03）

## 背景

目标是把原车语音「内嵌了哪些指令 / 键值」挖出来，为自建 voiceassist 提供接口参照。

车机：`10.218.36.197:5555`，Android 9 / S56_HQX（哪吒 L 同平台，高通 8155），root `/oemdata/xbin/su`。

## 提取方法

`tools/voiceassist/dump_stock_voice.sh` 在车机侧导出语音包（APK + shared_prefs + files）到 `/sdcard/stock_voice/`，`pull_stock_voice.sh` 拉回 PC（约 700MB），`extract_commands.py` 扫 APK 的 zip 条目。

核心包：

| 包 | APK 大小 | 角色 |
|---|---|---|
| `com.mengbo.speechagent` | 23MB | 指令主体，545 个接口里绝大多数出自这里 |
| `com.mengbo.mbspeechserver` | 5.5MB | 底层语音服务 / 音频焦点 |
| `com.tencent.supercar` | 382MB | 腾讯叮当语音，TTS 话术 / 音色 / 唤醒配置 |
| `com.tencent.supercaragent` | 32MB | 叮当 agent |
| `com.tencent.wecarnavi` | 195MB | 腾讯地图导航（56 个导航接口） |

提取脚本两个关键坑（已修）：
1. Python 3.13 下 `r'[\u4e00-\u9fff]'.encode()` 会变成字面 `\u`，报 `bad escape \u` → 改为先 `decode('utf-8','ignore')` 再用文本正则。
2. UTF-16LE 字节正则被 `\x00` 打断字符类 → 同样先 decode 再匹配。
3. 400MB 的 supercar.apk 必须跳过 `.so/.png/.mp3` 等二进制条目，否则扫不动。

## 成果一：545 个语音指令接口（`Command://`）

原车不是直接调 VHAL property，而是走 `Command://Tencent.<域>.<动作>` 的语义接口，由 speechagent 路由到对应 App / 车控服务。

**接口域分布**：

| 域 | 数量 | 说明 |
|---|---|---|
| `Tencent.CarInfo.*` | 172 | 状态查询（车窗/座椅/灯光/雨刷/充电等） |
| `Tencent.CarCtrl.*` | 96 | 车控执行（门锁/灯光/驾驶模式/音量等） |
| `Tencent.OpenSettingsPage.*` | 74 | 打开各类设置页 |
| `Tencent.Navigation.*` | 56 | 导航全流程 |
| `Tencent.GlobalCtrl.*` | 31 | 全局控制 |
| `Tencent.PhoneCall.*` | 10 | 电话 |
| `Tencent.ACCtrl.*` | 9 | 空调（温度/风量/除雾/吹风模式） |
| `Tencent.Scene.*` / `Scenario.*` | 15 | 场景模式 |
| `Tencent.Music.*` | 7 | 音乐播放 |
| `Tencent.SeatCtrl.*` | 4 | 座椅 |
| `Tencent.WindowCtrl.*` / `SkylightCtrl.*` | 4 | 车窗 / 天窗 |
| 其他 | ~60 | FM、氛围灯、雨刷、相册、录音、新闻、播客等 |

**高频车控接口举例**：

```
Tencent.WindowCtrl.Open / Close
Tencent.SkylightCtrl.Open / Close
Tencent.ACCtrl.SetTemperature / SetAirVolume / OpenDefrost / CloseDefrost
Tencent.ACCtrl.SetWindDirection / SetWindDirectionAndMode / SetSterilization
Tencent.CarCtrl.LockTheDoor / UnlockTheDoor / LockTheWindow / UnlockTheWindow
Tencent.CarCtrl.SetHeadlight / SetDriveMode / SetSoundFieldMode / SetMassageMode
Tencent.Music.Play / PlayAlbum / PlayFavorite / OpenLyrics / CloseLyrics
Tencent.Navigation.AddWaypoints / ChooseRoute / CloseTrafficReport / Cancel
```

完整 545 条见 `17-stock-voice-command-interfaces-2026-12-03/car_command_interfaces.txt`。

## 成果二：909 条中文指令 / 话术串

从 APK 资源里提取的中文串（含真实指令和 TTS 提示语），分类计数：导航 80、播放 61、关闭 60、打开 56、座椅 35、空调 14。完整见同目录 `commands.txt`。

典型原车话术（体现车控边界）：
- `空调温度设置仅支持十六度到三十度之间`
- `空调风量设置仅支持零到七之间`
- `座椅加热调节档位仅支持一到三档`
- `天窗打开程度仅支持百分之零到百分之一百之间`

这些边界值是我们自建车控时校验范围的直接依据。

## 成果三：真实配置文件（原样归档）

### wakeup.cfg（唤醒词）

```json
{"factoryFixWakeupAlias":"ni3hao3icar","factoryFixWakeupWord":"你好icar",
 "factoryFixWakeupWordShown":"你好，iCar","saveWakeupPcm":false,"pcmExpiredDuration":6}
```

原车固定唤醒词「你好 iCar」，和我们自建的「你好小鸡」互不冲突。

### tts_speaker_map.json（6 种音色）

| id | 名称 | 示例 |
|---|---|---|
| wy | 叮当 | 我在 |
| libai | 李白 | 朋友有何托付 |
| daji | 妲己 | 主人有何吩咐 |
| xmini | 哪吒 | 我在 |
| nasheng | 女童 | 我在 |
| **yunyu** | **云羽（默认）** | 我在 |

### play_tts_text.json（话术模板）

关键条目 —— 用户此前反馈「没叫却听到女声『主人我在呢 / 我走了』」，与原车话术高度重合：

```
wakeUpAll:       我在哟|在呢|你说|我在|嗯哼|我在听哦
wakeUpWithDriver: {name}，我在|{name}，请吩咐|{name}，请说
timeoutSecondTip: 有需要再叫我吧|没事的话我先走啦|我先走了哦|一会儿再叫我吧
timeoutFirstTip:  我在听呢|你说，我听着呢|嗯哼，你说
```

**后续定性**（见 12-03 工作日志）：force-stop `com.icar03.voiceassist` + `com.icar03.micprobe` 后声音消失，实锤声源是我们 App 的 KWS 误触发 + 预录 TTS；话术/音色明显照搬原车配置。`Kws.java` 已加固（THR 0.12→0.08、能量门、ZCR 门、连续 2 帧、冷却 30s），并默认关闭本地唤醒。

### skill_config.json（场景禁用清单）

小憩模式（sceneType 6）下禁用：`Navigation`、`CarCtrl.UnlockTheDoor`、`OpenSettingsPage`、`CarCtrl.RestoreSystemFactorySetting` 等 14 项。自建语音做场景策略时可参照。

## 成果四：property_ids.txt（误报，别当车控键值）

68 个「疑似 CarProperty ID」全来自 wecarnavi，**无一命中已知 VHAL 属性**（FAN_SPEED 0x15400500 / TEMP_SET 0x15600503 等都没出现）。判定为资源 ID 误报。

**真正的车控键值仍以 16 号文档实测为准**：
- FAN_SPEED `0x15400500`，area 0
- TEMP_SET `0x15600503`，**必须三区 0 / 0x1000 / 0x2000 同写**
- WINDOW_POS `0x14400a00`、DEFROSTER `0x13200504`、DOOR_LOCK `0x16200b02`（area 待实测）

## 结论：两条路线的取舍

| 路线 | 接口 | 优点 | 缺点 |
|---|---|---|---|
| A. 调原车 `Command://` | 545 个语义接口 | 覆盖全、有原车校验和话术 | 需要原车 App 配合 / 广播鉴权，未验证能否从第三方 App 发起 |
| B. 自建 CarDaemon 写 VHAL | 裸 property ID | 已实测可用、完全自主 | 要自己找 area / 值域，覆盖面窄 |

当前自建走 B（已打通车控）。A 的价值在于**接口清单即需求清单**：知道原车支持什么，按优先级补 B 的实现； mediator 能否直接发 `Command://` 待上车验证。

## 附：自建语音当前状态（2026-12-03）

- ASR：硅基流动 SenseVoiceSmall（充值后实测 200，0.36s），火山链路退居二线
- LLM：Agnes 通用免费；实时问题走百度免费独立搜索 `/v2/ai_search/web_search` + Agnes 组织答案（绕开欠费的 ernie-5.1）
- TTS：硅基流动 CosyVoice2；失败兜底
- 网络：不绑 WiFi，逐 INTERNET 网络显式选路；车机实测 Agnes / 硅基流动 HTTP 200
- KWS：加固后默认关闭，只留按钮唤醒；`start.sh kws-on/kws-off` 可切
