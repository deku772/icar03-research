# 09 — /vendor 块级只读的实测证据，与开机自启加固方案（2026-11-29）

> 前序：[08 — 通过厂商 telnetd 获取 root](08-root-obtained-vendor-telnetd-2026-11-29.md)
>
> 本文回答两个问题：**能不能改 `/vendor/bin/mount_nfs.sh` 一劳永逸地关掉那个 root telnetd？**
> 答案是不能。以及在这个前提下，**怎样做到重启后依然保持封锁**。

## 0. 结论摘要

| 结论 | 证据 |
|---|---|
| `/vendor`、`/system` 在**块设备层**就是只读的 | `/sys/block/vdc/ro=1`、`/sys/block/vda/ro=1`、`/sys/block/vdb/ro=0` |
| 写入不会被"静默丢弃"，而是明确 `EIO` | `EXT4-fs warning (device dm-0): ext4_end_bio: I/O error 10` |
| 写失败**不会损坏介质** | 重启后 `mount_nfs.sh` md5 回到 `189ed679a68e1bf5e26e7473e5470d8d`，869 B，mtime 未变 |
| `vdc` 不是 dm-verity，是纯线性映射 | `/sys/block/dm-0/dm/uuid` 为空；`dm-0/slaves/vdc` |
| `bulk` 分区中只有 `/data`、`/oemdata`、`/earlydata`、`/navidata`、`/data_ext` 可写 | 上表 `ro` 标志 + `/proc/mounts` |
| 唯一可行的持久化通道是 `BOOT_COMPLETED` 应用 | 可写分区里没有任何 `init` `exec` 钩子 |
| 方案已实机验收 | 重启后 `uptime=45.54s` 自动写入 `DROP tcp dpt:23`，外部连接 `TimeoutError` |

## 1. 动机

08 里的加固是运行时 `iptables -I INPUT -p tcp --dport 23 ! -i lo -j DROP`，重启即失效。
根因在 `/vendor/bin/mount_nfs.sh` 第 5 行：

```sh
busybox telnetd -l /system/bin/sh
```

无认证、`user root`、`oneshot`、`late_start`，监听 `[::]:23`。要"彻底解决"就得让这行不再暴露。

## 2. 直接改 vendor 的尝试（失败，但结论有价值）

### 2.1 前置判断都指向"可以改"

```
/dev/block/dm-0 /vendor ext4 ro,seclabel,relatime,discard
/sys/block/dm-0/dm/uuid        -> (空)          # 不是 verity
/sys/block/dm-0/slaves/vdc     -> virtio_blk    # 纯线性映射
getprop | grep -i verity       -> (无)
getenforce                     -> Permissive
```

无 dm-verity、无 AVB 属性、SELinux 宽容模式。`mount -o remount,rw /vendor` 也确实成功，
`/proc/mounts` 变成 `rw`。

### 2.2 写入"成功"，落盘失败

用同目录临时文件 + 原子 rename 写入（避免原地覆盖导致断电截断）：

```
cp payload /vendor/bin/.mn.new && chown 0:2000 && chmod 755 && chcon u:object_r:qti_init_shell_exec:s0
sh -n .mn.new            -> OK
mv -f .mn.new mount_nfs.sh
md5sum mount_nfs.sh      -> 912380cfe5bc79d95a137d04b093ca94   # 新内容，读得到
```

`mv` 返回 0，`md5sum` 读到的是新内容 —— 一切看起来都对。然后 `sync`：

```
EXT4-fs warning (device dm-0): ext4_end_bio:323: I/O error 10 writing to inode 2210
Buffer I/O error on device dm-0, logical block 255206
Buffer I/O error on dev dm-0, logical block 0, lost async page write
... （连续数十条 lost async page write）
```

之后连读都坏了：

```
md5sum /vendor/bin/mount_nfs.sh -> Structure needs cleaning
EXT4-fs error (device dm-0): ext4_lookup:1593: inode #438: deleted inode referenced: 535
EXT4-fs error (device dm-0): __ext4_new_inode:1120: failed to insert inode 2210: doubly allocated?
```

`mount -o remount,ro /vendor` 也报 `I/O error` —— 脏页永远冲不下去，所以回不到只读。

### 2.3 真相：块层只读

```
/sys/block/vda/ro = 1     # system
/sys/block/vdc/ro = 1     # vendor（dm-0 的后端）
/sys/block/vdb/ro = 0     # data
/sys/block/vdi/ro = 0     # oemdata
```

`dm-0` 自己是 `ro=0`，所以 VFS 层允许 `remount,rw`、允许 `cp`/`mv`（都只改页缓存），
但请求最终落到 `vdc` 时被块层以 `EIO` 拒绝。**这是 hypervisor 给的只读磁盘后端，不是文件系统权限，也不是 SELinux。**

### 2.4 介质未损的验证

重启后：

```
md5sum /vendor/bin/mount_nfs.sh -> 189ed679a68e1bf5e26e7473e5470d8d
ls -l                            -> 869 B, 2026-04-08 23:55   # 原始 mtime
grep ' /vendor ' /proc/mounts    -> ro,seclabel,relatime,discard
df -h /vendor                    -> 966M used（与写前一致）
```

写入前的 `vdc` 整卷备份 `e2fsck -fn` 全绿（2209/129024 files，0.8% non-contiguous）。
所有写都被拒 → 介质上一个字节没变。

**这条结论同时强化了 08 里的救砖分析**：`/system` 的 `ro=1` 意味着
"把 su 装进 `/system/xbin`"从来就不是一个选项，根本不存在"remount 有砖风险"，
是物理上写不进去。

## 3. 持久化方案选型

前提：`/vendor`、`/system` 不可写；可写的是 `/data`、`/oemdata`、`/earlydata`、`/navidata`、`/data_ext`。

逐个排除：

| 方案 | 结论 |
|---|---|
| `init` rc 里从可写路径 `exec` | 无。`grep -rE "exec .*(/data/\|/oemdata\|/earlydata)" /vendor/etc/init/` 空 |
| `/data/local/userinit.sh` | 无支持（非标准 Android，`init.qcom.post_boot.sh` 里也没有） |
| PATH 劫持（往 PATH 前部丢个假 `busybox`） | 不可行。PATH 里的 `/sbin`→`/system/bin`、`/vendor/bin` 全在只读分区 |
| `persist.*` 属性触发 rc | 无相应 `on property:` 触发器存在 |
| **`BOOT_COMPLETED` 应用** | 可行，唯一路径 |

另一个更优雅的方向顺带验证了：**busybox 1.31.0 的 `telnetd` 支持 `-b ADDR`**：

```
busybox telnetd -b 127.0.0.1 -p 8023 -l /system/bin/sh
netstat -> tcp 0 0 127.0.0.1:8023 LISTEN   # 只绑回环
外部连接 -> ConnectionRefused
回环连接 -> uid=0(root)
```

所以如果哪天 `/vendor` 可写了（QNX 侧改后端镜像），把第 5 行换成
`busybox telnetd -b 127.0.0.1 -l /system/bin/sh` 是比 iptables 更干净的解法 ——
不开放端口，不依赖任何规则存活。补丁文件留在 `root/app/mount_nfs.sh.patched`（未部署）。

## 4. 实现：开机自启加固 App

### 4.1 两个坑

1. **`BOOT_COMPLETED` 是受保护广播**。`adb shell am broadcast -a android.intent.action.BOOT_COMPLETED`
   直接被 AMS 拒（`SecurityException`，详见 `ActivityManagerService.onTransact` 栈），
   所以不能靠 shell 模拟开机广播做测试。
2. **新装的包是 `stopped=true`**，收不到任何隐式广播。必须先启动一次组件清除该标记
   （`stopped=false notLaunched=false`）才会收到 `BOOT_COMPLETED`。

第 2 点顺带决定了设计：不能只有一个 Receiver，要有一个极小的 Activity
（`Theme.NoDisplay` + `noHistory`，`onCreate` 里 `finish()`），装完启动一次，顺便立即执行加固。

### 4.2 结构

```
com.icar03.harden
├── BootReceiver       BOOT_COMPLETED → goAsync() → 线程 → 连 127.0.0.1:23 下发规则
└── MainActivity       首次启动清 stopped 标记 + 立即执行一次
```

下发的命令：

```sh
export PATH=/vendor/bin:/system/bin
/system/bin/iptables -C INPUT -p tcp --dport 23 ! -i lo -j DROP 2>/dev/null \
  || /system/bin/iptables -I INPUT -p tcp --dport 23 ! -i lo -j DROP
{ echo "[$(date)] harden applied, uptime=$(cut -d' ' -f1 /proc/uptime)"; \
  /system/bin/iptables -L INPUT -n | head -6; } > /data/local/tmp/icar03_harden.log
```

权限只有两个：`INTERNET`（连回环也要）、`RECEIVE_BOOT_COMPLETED`。
`targetSdk=28`，`minSdk=28`，自签名（非平台签名），不申请任何 signature 级权限。
连接失败会重试 3 分钟（`late_start` 的 telnetd 与 `BOOT_COMPLETED` 先后顺序不保证）。

### 4.3 构建

```sh
javac -source 8 -target 8 -cp android.jar -d classes src/com/icar03/harden/*.java
d8 --min-api 28 --lib android.jar --output dexout classes/com/icar03/harden/*.class
aapt2 link -o base.apk --manifest AndroidManifest.xml -I android.jar \
  --min-sdk-version 28 --target-sdk-version 28
# 把 classes.dex 加进 base.apk（zip），再 zipalign -p 4，再 apksigner sign
adb install -r icar03-harden.apk
adb shell am start -n com.icar03.harden/.MainActivity   # 只需一次
```

注意：Windows 上 `javac` / `d8` / `aapt2` 是原生程序，路径必须写 `D:/...`，
用 MSYS 的 `/d/...` 会报 "package android.content does not exist"。

### 4.4 实机验收

安装后首次启动（uptime 400s）：

```
[Sun Nov 29 23:10:48 CST 2026] harden applied, uptime=400.14
Chain INPUT (policy ACCEPT)
target     prot opt source               destination
DROP       tcp  --  0.0.0.0/0            0.0.0.0/0            tcp dpt:23
```

重启后（无人工干预）：

```
[Sun Nov 29 23:12:07 CST 2026] harden applied, uptime=45.54
/sys/block/... iptables -L INPUT -n -v
0     0 DROP       tcp  --  !lo    *       0.0.0.0/0   0.0.0.0/0   tcp dpt:23
```

外部可达性：

```
[device-ip]:23 -> TimeoutError        （DROP，不是 ConnectionRefused）
adb shell /oemdata/xbin/su -c id -u -> 0
```

`uptime=45.54s` 说明是 `BOOT_COMPLETED` 自动触发，不是残留。

## 5. 残余风险（未解决，也不打算"解决"）

1. **本机任何 App 仍可通过 `127.0.0.1:23` 拿到 root**。telnetd 没有认证，
   这是厂商设计，改不了（`/vendor` 只读）。加固只关掉了**网络侧**暴露，
   没有也不可能关掉本机侧。
2. 卸载 `com.icar03.harden` 或 `pm clear` 它，开机规则就不再自动添加。
3. 规则只在开机加一次。若运行期有其他网络管理组件 `iptables -F`，
   规则会丢；需要时重新 `am start` 一次即可。
4. `mount_nfs.sh` 里还有 `busybox mount -t nfs 192.168.1.1:/data /mnt/nfs` 和
   `mount --bind /mnt/nfs/photo/avm /data/avm/photo`（AVM 环视照片写进 NFS 共享）。
   `192.168.1.1` 是**车内以太网**（`eth0=192.168.1.3`，ping 0.29 ms，ttl=255），
   属车内服务，不是外网，未改动。
