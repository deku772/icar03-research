# iCAR03 车机 Root 获取记录（2026-11-29）

> 前序研究（CVE 排查、内核配置、KASLR 泄露、备份）见
> [01 — Root 与语音系统研究](01-root-and-voice-2026-11-29.md) 与
> [05 — Root 实操侦察](05-root-exploit-recon-2026-11-29.md)。
> 本文只记录**实际拿到 root 的过程与结果**，全部结论来自实机。
> 配套工具与编译说明：[`root/README.md`](../root/README.md)。

---

## 1. 结论速览

| 项 | 结果 |
|---|---|
| root 是否拿到 | **是**，`uid=0(root)`，`context=u:r:qti_init_shell:s0`，CapEff=`0x3fffffffff`（完整） |
| 用了什么漏洞 | **没用漏洞**。厂商在自己的启动脚本里留了免认证 root telnetd |
| 改了系统分区吗 | **没有**。`/system`、`/vendor`、boot 一个字节未动 |
| 提权路径 | `/vendor/bin/mount_nfs.sh` → `busybox telnetd -l /system/bin/sh` |
| 持久性 | 开机自启（init service `mount_nfs`），重启后仍在 |
| 当前 shell | `adb shell` 仍是 uid 2000，需经 `/oemdata/xbin/su` 提权 |
| SELinux | Permissive（不影响） |

---

## 2. 突破点：厂商 telnetd 后门

### 2.1 发现过程

前面几轮研究一直卡在「没有 vmlinux → 算不出符号偏移 → 打不了内核 CVE」。
换个思路：**不找漏洞，先找厂商留下的特权面**。

枚举 uid 0 用户态进程时命中：

```
2038   1  root  busybox telnetd -l /system/bin/sh
```

`/proc/net/tcp6` 确认监听 `[::]:23`（state `0A` = LISTEN）。

### 2.2 根因

`/vendor/bin/mount_nfs.sh`（全文 30 行）：

```sh
#! /vendor/bin/sh
echo "start to mkdir /mnt/nfs" > /dev/kmsg
busybox mount -t nfs 192.168.1.1:/data /mnt/nfs -o nosuid,nolock 2>&1 | tee /dev/kmsg

busybox telnetd -l /system/bin/sh          # <-- 无条件，无认证，root 身份

sleep 2
...（后面是 photo 目录 bind mount 与 logd 开关）
```

启动来源：

```
/vendor/etc/init/hw/init.ADP_MENGBO.rc:116    start mount_nfs
/vendor/etc/init/hw/init.ADP_MENGBO.rc:397    service mount_nfs /vendor/bin/mount_nfs.sh
                                              class late_start / user root / oneshot
```

即：**每次开机，init 以 root 身份跑这个脚本，脚本无条件拉起 `telnetd -l /system/bin/sh`**，
监听所有网卡（`[::]:23`，v4-mapped），**无用户名密码**。

### 2.3 验证

```
$ adb forward tcp:2323 tcp:23
$ telnet 127.0.0.1 2323
:/ # id
uid=0(root) gid=0(root) groups=0(root),1000(system) context=u:r:qti_init_shell:s0
```

`CapEff: 0000003fffffffff` —— 完整 capabilities，比任何 setuid 方案都干净。

### 2.4 安全影响（必须知道）

这台车**只要连上任意一个和攻击者同网段的 WiFi/热点，对方就能免密拿到 root**。
不是理论风险：原厂状态即如此，和本次研究无关。
2026-11-29 21:39 已加 iptables 规则只放行本机，但**该规则不持久，重启后失效**，
重启后需重跑 `/oemdata/xbin/harden.sh`。

---

## 3. Root 通道（三种用法）

### 3.1 设备内 `su`（推荐，最常用）

```
adb shell /oemdata/xbin/su -c "id"
adb shell /oemdata/xbin/su -c "pm disable-user com.tencent.supercar"
adb shell /oemdata/xbin/su          # 交互式，直接是 root shell
```

- 不依赖 `adb forward`，设备内部自己连 `127.0.0.1:23`。
- `/oemdata` 是真实 ext4 分区（persistent），重启不丢。

### 3.2 PC 端直连（批量/脚本）

```bash
adb forward tcp:2323 tcp:23
# 然后 telnet 127.0.0.1 2323，或：
python root/tools/rsh.py 'sh /path/on/device.sh'
```

`rsh.py` 已封装：自动过滤 telnet IAC、去回显、用随机定界符切出干净 stdout。

### 3.3 从 PC 直接 telnet 车机（不推荐，已被 iptables 拦）

---

## 4. 为什么不用 setuid su

先试的正统做法，实测失败，记录原因避免后人重复：

| 步骤 | 结果 |
|---|---|
| 编译 aarch64 静态 su | TLS segment underaligned（Android 9 Bionic 要求 64 字节对齐）→ 改动态链接 |
| 动态链接 su + `/oemdata/xbin/su` 4755 | 目录 `drwx------` 导致 uid2000 无法穿越 → 改 755 |
| `chmod 4755` 后再执行 | `uid=2000 euid=0` —— **setuid 生效了** |
| 但 `setuid(0)` 报 EPERM | `CapEff: 0000000000000000` —— Android 把 setuid 进程的 capabilities 清空了 |

结论：**euid 0 但零 caps 是二等 root**，`mount`/`chown`/`setuid`/改 sysctl 全不行。
所以 `su` 改成「连本地 root telnetd 的桥接客户端」，拿真 root：

```
su -c "<cmd>"  →  M=SUX$RANDOM$RANDOM; echo $M; <cmd>; echo $M; exit
                  两个 marker 之间即纯输出
```

源码 [`root/src/su.c`](../root/src/su.c)，产物 `/oemdata/xbin/su`（10736 B）。

---

## 5. 分区图谱（实测，A/B 双份）

`/dev/block/by-name` **不存在**（QNX virtio，无分区表命名）。全部为裸 `vdX`。

| 设备 | 大小 | 用途 |
|---|---|---|
| vda | 6.0 G | system（当前槽，挂 `/`） |
| vdb | 68.5 G | `/data` |
| vdc | 2.0 G | vendor（经 dm-0 挂 `/vendor`） |
| vdd | 32 M | `/mnt/vendor/persist` |
| vde | 170 M | `/vendor/firmware_mnt`（vfat） |
| vdf | 2 M | `/vendor/bt_firmware`（vfat） |
| vdg | 1 M | 疑似 misc（A/B 槽位控制块） |
| vdh | 100 M | `/earlydata` |
| vdi | 100 M | `/oemdata` ← su 与 harden.sh 在这里 |
| vdj | 1.5 G | `/data_ext` |
| vdk | 10.5 G | `/navidata`（地图） |
| vdl / vdm / vdn / vdo | 6G / 2G / 170M / 2M | 上述 system/vendor/firmware/bt 的 B 槽 |
| sda | 59 G | USB 存储（`/mnt/media_rw/udisk`） |

**关键限制**：guest 内**没有 boot 分区**。内核与 ramdisk 在 QNX 侧，
guest 看不到也 dd 不出来。这有两面性：

- 坏消息：拿不到 vmlinux，之前 CVE 路线仍缺符号偏移。
- 好消息：**从这里也不可能刷坏 boot，刷砖风险天然被限制在 system/vendor**。

另外无 AVB、无 dm-verity（`ro.boot.verifiedbootstate` / `veritymode` 均空），
`/system` 若改不会被签名校验拦，但**本次没有改**。

---

## 6. 备份清单与恢复路径

按用户硬性要求，动任何东西之前先备份。

### 6.1 已落地

设备内：`/data/root-backup-20261129/`（262 MB）
本机：`root-backup/2026-11-29b/`（不入库，仅本地留存）

| 文件 | 说明 |
|---|---|
| `vdd.img` (32 M) | persist —— 标定/密钥，**最不能丢** |
| `vdg.img` (1 M) | 疑似 misc / 槽位控制块 |
| `vdf.img` (2 M) | bt_firmware |
| `vdo.img` (2 M) | bt_firmware B 槽 |
| `vdh.img` (100 M) | earlydata |
| `vdi.img` (100 M) | oemdata（含已安装的 su） |
| `etc_configs.tgz` (26 M) | `/system/etc` + `/vendor/etc` 全量 |
| `partitions.txt` / `mounts.txt` / `getprop.txt` / `dev_block.txt` / `system_tree.txt` / `vendor_tree.txt` | 结构快照 |
| `SHA256SUMS.txt` | 镜像校验 |

配置包 SHA256：`9050f12c63931e8131b91d3db8491557ed019beef2c83e940fae35b912054806`

### 6.2 恢复

回写任意分区（示例 persist）：

```
dd if=/path/vdd.img of=/dev/block/vdd bs=1048576
sync
```

回写 `/oemdata` 会连带删掉 `su` 与 `harden.sh`，需重装。

### 6.3 未备份（并有原因）

- `boot` / `vmlinux`：guest 内不存在，见 §5。
- `system`(6G) / `vendor`(2G)：本次未修改，未做镜像。**如果要改 `/system`，必须先 dd 整卷**：
  ```
  dd if=/dev/block/vda of=/data/sys_a.img bs=1048576     # 6G，需 62G 空闲中的 6G
  ```

---

## 7. 下一步可选项（未执行，等决策）

| 选项 | 收益 | 风险 |
|---|---|---|
| `pm disable-user com.tencent.supercar` | 语音常驻 413 MB PSS 直接释放 | 可逆；语音功能停用 |
| 改 `/sdcard/tencent/wecarspeech/cfg/comm.cfg` | 关热词，省 ~15 MB | 低，纯配置 |
| 把 `su` 装进 `/system/xbin`（PATH 内） | 任意 app / `adb shell` 直接 `su` | 需 remount `/system` rw，唯一有砖风险的步骤；建议先 dd 整卷 |
| 上 Magisk | 模块化 root | 需 boot.img，guest 拿不到 → 不可行 |
| 继续内核 CVE | 无必要（已有等价 root） | — |

---

## 8. 命令速查

```bash
export MSYS_NO_PATHCONV=1
D=10.50.249.197:5555

# 连接 / 断线重连（切 WiFi 会断，不是 panic）
adb connect $D
adb -s $D shell 'cat /proc/uptime; getenforce'

# root
adb -s $D shell '/oemdata/xbin/su -c id'
adb -s $D shell '/oemdata/xbin/su -c "grep CapEff /proc/self/status"'

# 加固（重启后需重跑）
adb -s $D shell '/oemdata/xbin/su -c "sh /oemdata/xbin/harden.sh"'

# PC 端 root 脚本通道
adb -s $D forward tcp:2323 tcp:23
python root/tools/rsh.py 'sh /data/local/tmp/xxx.sh'

# 备份再现
adb -s $D shell '/oemdata/xbin/su -c "dd if=/dev/block/vdd of=/data/bk/vdd.img bs=1048576"'
```

---

## 9. 文件索引

| 路径 | 内容 |
|---|---|
| `root/README.md` | 工具说明、复现步骤、分区图谱、恢复能力分析 |
| `root/src/su.c` | su 源码（telnetd 桥接） |
| `root/tools/rsh.py` | PC 侧 root 命令通道 |
| `root/tools/harden.sh` | 关闭 :23 外网访问 |
| `research/05-root-exploit-recon-2026-11-29.md` | 前序 CVE/KASLR 侦察（本文的否证背景） |
| `research/01-root-and-voice-2026-11-29.md` | 内核配置、备份、语音进程拓扑 |

---

## 10. 语音包停用（2026-11-29 22:06）

```
pm disable-user --user 0 com.tencent.supercar
pm disable-user --user 0 com.tencent.supercaragent
am force-stop  --user 0 com.tencent.supercar
am force-stop  --user 0 com.tencent.supercaragent
```

两包均为 `PERSISTENT`（supercaragent 还是 `sharedUser=android.uid.system`），`kill -9` 后 AMS 立即重启，进程名会一直存在。但 `disabled-user` 生效后 PSS 大幅下降——语音引擎不再加载，只剩 binder 存根。

| 进程 | 停用前 PSS | 停用后 PSS |
|---|---:|---:|
| `com.tencent.supercar:speechserver` | 399,722K | 23,438K |
| `com.tencent.supercar` | 28,595K | 21,792K |
| `com.tencent.supercaragent` | 14,963K | 11,713K |
| `com.tencent.supercaragent:daemon` | 10,437K | 11,322K |
| **合计** | **453,717K** | **68,265K** |

净释放 ≈ 385 MB。重启后这些进程不会再生（`enabled=3` 持久）。恢复命令：

```
pm enable com.tencent.supercar
pm enable com.tencent.supercaragent
```

## 11. 恢复能力分析（回答「备份整卷能否救砖」）

```
/proc/cmdline:
console=ttyAMA0 ... root=/dev/vda init=/init
androidboot.bootdevice=/dev/disk/system_b skip_initramfs=1
```

- `skip_initramfs=1` → 无 initramfs 阶段，内核直接 mount `/dev/vda` 作 root
- guest 内**没有** boot / recovery / ramdisk 分区，没有 fastboot，没有 `bootctl`
- `vda` 的 ext4 元数据损坏 → mount root 失败 → kernel panic，**没有任何 shell**
- panic 发生在 init 之前，`mount_nfs.sh`（`class late_start`）不会执行 → **telnetd 这条救命通道同步失效**

结论：

| 环节 | 是否可行 |
|---|---|
| `dd` 读出 6G 整卷（385 MB/s，16 秒） | ✅ 可行，已验证 |
| 设备内把镜像 dd 回 `vda` | ❌ 写回需要 root shell，root shell 依赖 init 跑通 |
| recovery / fastboot 恢复 | ❌ guest 内均不存在 |
| QNX 宿主侧替换 `vda` 后端镜像文件 | ⚠️ 理论唯一通路，需先验证 QNX 侧可访问 |
| 9008 / EDL | ⚠️ 未验证该板是否开放 |

即：**备份整卷 ≠ 可恢复**，缺的是「写回通路」而不是「镜像」。

因此 `su` 保持放在 `/oemdata/xbin/`（独立分区，不进 init 关键路径），不 remount `/system` 或 `/vendor`。代价只是命令行要写全路径。

`vda` 整卷镜像已双份落地：设备 `/data/root-backup-20261129/vda.img`、本机 `root-backup/2026-11-29b/vda.img`，两端 `sha256sum` 一致 = `26cadc38e27c237c7b383c4bb96ab3955c47303f435f8226dc42c25bf681d205`，`e2fsck -fn` 无错误。用途限于离线分析、与 OTA 版本 diff，**不能作为救砖手段**。
