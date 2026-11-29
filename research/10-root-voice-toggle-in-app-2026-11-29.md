# 10 — root / 语音开关并入热点控制 App（2026-11-29）

> 承接 [09](09-vendor-block-readonly-and-boot-harden-2026-11-29.md)。root 已到手、`/vendor` 改不动，
> 剩下的日常操作（停/开语音、开/关 root 通道）不再依赖 adb，全部收进 `icar03-hotspot` APP v1.4。
> APP 源码与完整说明见仓库 [`deku772/icar03-hotspot`](https://github.com/deku772/icar03-hotspot)。

## 结论

| 项 | 结果 |
|---|---|
| APP 里直接跑 root 命令 | ✅ 可以，不需要 exec `su`，Socket 连 `127.0.0.1:23` 就是 root |
| 语音停/开 | ✅ `pm disable-user` / `pm enable`，`enabled=3` 持久，重启保持 |
| root 开/关 | ✅ 两档 iptables，本 APP uid 豁免，外部 23 端口两档都封死（v4+v6） |
| 开机保持 | ✅ `BOOT_COMPLETED` → 探测 telnetd → 重放规则，实测第 1 轮成功 |
| 关闭后自救 | ✅ APP 内按钮，或 `am broadcast -n com.icar03.hotspot/.CmdReceiver … root-open` |

## 1. App 侧 root 通道

`/oemdata/xbin/su` 是给命令行用的；App 里不必 exec 它（`untrusted_app` 对 `/oemdata` 的 exec 权限不确定），
直接开 Socket 走同一条回环通路即可 —— 这正是 `com.icar03.harden` 已经验证过的路径。

协议在客户端加两个随机标记，把命令输出夹住：

```
export PATH=/system/bin:/vendor/bin:/oemdata/xbin
echo SUXB<rand>
<cmd>
echo RC=$?
echo SUXE<rand>
exit
```

telnetd 会回显上行输入，标记出现 4 次；取 `lastIndexOf` 落在输出区，天然跳过回显。
IAC（`0xff`）必须按 `WILL/WONT/DO/DONT + option`、`SB … SE` 分别剥掉，否则标记被撕碎。

## 2. root 两档的准确语义

| 档位 | 外部（LAN / 蜂窝） | 回环 `127.0.0.1:23` |
|---|---|---|
| 开启 root | DROP（IPv4 + IPv6） | 全开：本机任意进程、`adb forward`、`/oemdata/xbin/su` |
| 关闭 root | 同上 | 只有本 APP（uid 10066），其它应用与 adb 一律 REJECT |

```
iptables -N ICAR03_ROOT
iptables -I OUTPUT 1 -p tcp -d 127.0.0.1 --dport 23 -j ICAR03_ROOT
iptables -F ICAR03_ROOT
iptables -I INPUT 1 ! -i lo -p tcp --dport 23 -j DROP
ip6tables -I INPUT 1 ! -i lo -p tcp --dport 23 -j DROP
# 关闭档追加：
iptables -A ICAR03_ROOT -m owner ! --uid-owner 10066 -j REJECT
```

`-m owner` 只在 OUTPUT/POSTROUTING 有效，按 socket 属主匹配 —— 所以「本 APP 豁免」是内核级保证，
不会把自己锁死。uid 由 `Process.myUid()` 取，同包同名同签名重装不变。

补齐了 09 的漏洞：09 只加了 IPv4 的 DROP，而 telnetd 监听 `[::]:23`，IPv6 侧原本没有规则。

## 3. 语音的坑

两个包是 `PERSISTENT`，`am force-stop` 实测**杀不掉**（PID 不变、PSS 仍 399 MB）。
所以「关闭语音」的真实效果是：**立即禁用（`enabled=3`），引擎不再加载；内存要等下次上电才释放**。
之前记录的 453 MB → 68 MB 是重启后测的。APP 文案按这个事实写，不写「已释放」。

## 4. 实测（10.50.249.197）

| 用例 | 结果 |
|---|---|
| 关闭 root → `adb shell /oemdata/xbin/su -c id` | `root channel 127.0.0.1:23 unreachable` ✅ |
| 关闭状态下 APP 自查 | `root 通道 = 仅本应用` ✅ 豁免生效 |
| 关闭 → 重启 → adb su | 仍被拒 ✅ 开机重放生效 |
| 关闭状态广播 `root-open` | 恢复 `uid=0` ✅ 自救可用 |
| 关闭/开启语音 | `pm list packages -d` 对应变化 ✅ |
| 界面点按四组按钮 | 全部生效 ✅ |

## 5. 开发期命令

```bash
adb shell am broadcast -n com.icar03.hotspot/.CmdReceiver \
  -a com.icar03.hotspot.CMD --es cmd root-status
# root-open | root-locked | root-status | root-raw | voice-on | voice-off | voice-status
```

隐式广播（不带 `-n`）在本 ROM 不投递；新装 APK 处于 `stopped=true`，需先 `am start` 打开一次。
