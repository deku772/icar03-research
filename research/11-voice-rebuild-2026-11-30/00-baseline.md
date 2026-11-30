# 00 — 基线与约束

## 1. 已知事实（有实机证据，来自 icar03-research）

| 项 | 结论 | 证据来源 |
|---|---|---|
| Root | 有，`uid=0`，`CapEff=0x3fffffffff` 完整 | `08-root-obtained-vendor-telnetd` |
| root shell 形态 | telnetd 拉起的 `qti_init_shell`，非标准 adb root | 同上 |
| SELinux | Permissive（等于没有策略限制） | 同上 |
| `/proc/config.gz` | 可读 | 同上 |
| 系统分区 | 只读挂载，virtio_blk，无裸块节点 | 同上 |
| 语音进程 | `com.tencent.supercar:speechserver`，PSS 413MB / Native Heap 289MB | `01-root-and-voice` |
| 停用效果 | 两个包 `pm disable-user` 后 PSS 453→62MB，`enabled=3` 跨重启 | 同上 |
| 按键 | 隐式广播 `VOICE_BUTTON_FROM_SPEECH_AGENT_ACTION` | 同上 |

## 2. 待验证（P0 必须闭环）

| 项 | 为什么关键 | 验证手段 |
|---|---|---|
| 麦克风 input source 列表 | 决定第三方能不能采、能不能拿到 ECNS 输出 | `/vendor/etc/audio_policy_configuration.xml` |
| 是否有厂商私有 audio source | 有 → 标准 AudioRecord 可能拿到静音 | 反编译 supercar 的 `.so` strings |
| 停用语音包后按键广播是否还发 | 发送方可能就是被 disable 的包 | `logcat` 抓广播 |
| RAM 总量 / 可用 | 8155 车机常见 8G / 12G，决定能不能同时跑导航+投屏+语音 | `/proc/meminfo` |
| 8155 实际单核性能 | 决定 ASR 线程数和 RTF | 车机上跑 `sysbench` 或直接跑 sherpa-onnx bench |
| 通话抢占 mic 后能否恢复 | 常驻录音的最大隐雷 | 蓝牙通话中测 AudioRecord 状态 |

## 3. root 能力边界

能用：

- 直接读 `/vendor/etc`、`/system` 下任意文件（不需要 pull 整个分区）
- `pm grant` 任意运行时权限，`appops set` 任意 AppOp
- 把 APK 放 `/data/app` 并 chown 成 system uid 之外的任意 uid
- ALSA 层直采：`tinycap` / `tinymix` / `tinypcminfo`（前提是 `/dev/snd/*` 可见）
- `cmd deviceidle whitelist`、`am set-standby-bucket` 改保活策略
- 改 `/data` 下任意配置，跨重启保留

不该用：

| 想法 | 后果 | 替代 |
|---|---|---|
| `mount -o rw,remount /system` 塞系统 app | 无写回通路，坏一次拆机 | `/data/app` + root 授权 |
| 改 `/vendor/etc/audio_policy_configuration.xml` | 同上，且可能整机无声 | 先只读分析，确认必要再评估 |
| 刷 Magisk | 无 boot 分区可写，且会破坏 telnetd 后门 | 不需要，root 已经够了 |
| 关更多系统服务 | 车控/仪表联动依赖这些服务 | 只 disable 确认为纯语音的包 |

## 4. 硬约束

1. **Android 9 / API 28。** `targetSdk` 压 28，别升 29+（后台与前台服务限制会掐死常驻）。
2. **无 GMS。** 所有 Google 语音能力不可用，必须全本地或自建云。
3. **单 ABI arm64-v8a。** 8155 是 64 位，armeabi-v7a 不必要，能省一半包体。
4. **无 NPU 可用。** NNAPI 驱动太旧，ORT QNN EP 不现实，全部 CPU + XNNPACK + int8。
5. **车内噪声是 KWS 的最难场景。** 80km/h 路噪 + 音乐，开源 KWS 误唤醒率会明显高于实验室。
