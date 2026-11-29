# iCAR 03 车机 Root — 厂商预置 telnetd 后门

奇瑞 iCAR 03（MENGBO S56_HQX / msmnile）车机 Android 侧的 root 获取记录与配套工具。

> 本目录属于 [icar03-research](https://github.com/deku772/icar03-research) 仓库。
> 完整过程记录见 [`research/08-root-obtained-vendor-telnetd-2026-11-29.md`](../research/08-root-obtained-vendor-telnetd-2026-11-29.md)。
> 前序（未走通的）CVE / KASLR 侦察见 [`research/05-root-exploit-recon-2026-11-29.md`](../research/05-root-exploit-recon-2026-11-29.md)。

**结论：不需要任何内核漏洞。厂商在 `/vendor/bin/mount_nfs.sh` 里写了一行无条件启动的无认证 root `telnetd`，开机自启。**

## 目标环境

| 项 | 值 |
|---|---|
| 产品 / 品牌 | `S56_HQX` / `MENGBO` |
| Android | 9（SDK 28），`PQ3B.190801.002` |
| 平台 | `msmnile`（SM8150 系） |
| 构建日期 | 2026-04-08 |
| 构建类型 | `user` + `test-keys` |
| SELinux | `Permissive`（`getenforce` 实测），root 后域为 `qti_init_shell` |
| 内核 | 4.x，virtio 块设备，A/B 双槽 |

`test-keys` 容易误判为「平台签名泄露」。实测平台证书是厂商自有 key（`CN=Chitin / O=MengBo`），AOSP testkey 签不动，`otacerts.zip` 里的 `testkey.x509.pem` 也是同一把厂商 key。签名路径不通。

## 漏洞根因

```
init.ADP_MENGBO.rc:116    start mount_nfs
init.ADP_MENGBO.rc:397    service mount_nfs /vendor/bin/mount_nfs.sh
                          class late_start / user root / oneshot
```

`/vendor/bin/mount_nfs.sh` 第 5 行：

```sh
busybox telnetd -l /system/bin/sh
```

无参数、无认证、无绑定地址限制 → 监听 `[::]:23`，登录直接给 `uid=0`。

```
uid=0(root) gid=0(root) context=u:r:qti_init_shell:s0
CapEff: 0000003fffffffff
```

开机自启，`oneshot` 退出后 telnetd 仍在后台常驻，天然持久化。

## 复现

前置：设备 `adb` 可达（本记录用 `adb connect <ip>:5555`），同网段可访问 23 端口。

```bash
# 1. 确认后门进程
adb shell 'ps -A -o PID,USER,ARGS | grep telnetd'
# 2038  1  root  busybox telnetd -l /system/bin/sh

# 2. 转发并连接（本地 2323 -> 设备 23）
adb forward tcp:2323 tcp:23
python3 scripts/rsh.py 'id'

# 3. 或直接 nc
nc <device-ip> 23
```

`scripts/rsh.py` 会处理 busybox telnetd 的 IAC 协商字节（这也是「端口开着但没 banner」的误判来源）。

## su 客户端

设备上已有 root shell，但 `adb shell` 是 `uid=2000`，需要一层包装。`src/su.c` 是一个 telnetd 桥接客户端：连本机 `127.0.0.1:23`，用随机定界符切出命令输出，剥掉 IAC 和提示符。

```bash
# 交叉编译（NDK r25c）
aarch64-linux-android21-clang -O2 -o su src/su.c

# 安装（/oemdata 与 /earlydata 是仅有的两个无 nosuid 的可写 ext4，这里只用它存文件）
adb push su /data/local/tmp/su
adb shell /oemdata/xbin/su -c "cp /data/local/tmp/su /oemdata/xbin/su && chmod 755 /oemdata/xbin/su"

# 使用
adb shell /oemdata/xbin/su -c "id"
adb shell /oemdata/xbin/su          # 交互式
```

> **setuid 路线不通**，不要重复尝试。Android 对 setuid 二进制会清零 capabilities：`euid=0` 但 `CapEff=0`，此时 `setuid(0)` 返回 EPERM，做不了 `mount` / `chown`。只有 real uid 0 加完整 caps 才算真 root，所以必须走 telnetd。

## 分区图谱

无 `by-name` 符号链接，无 AVB，无 dm-verity。全部 virtio 块设备：

| 设备 | 大小 | 用途 |
|---|---|---|
| `vda` | 6G | `/`（system，`root=/dev/vda`）当前槽 |
| `vdl` | 6G | system B 槽 |
| `vdb` | 68.5G | `/data`（nosuid） |
| `vdc` | 2G | `/vendor`（dm-0） |
| `vdm` | 2G | vendor B 槽 |
| `vdd` | 32M | `persist`（标定/密钥） |
| `vde` / `vdn` | 170M | `firmware_mnt` |
| `vdf` / `vdo` | 2M | `bt_firmware` |
| `vdg` | 1M | misc |
| `vdh` | 100M | `/earlydata` |
| `vdi` | 100M | `/oemdata` |
| `vdj` | 1.5G | `/data_ext` |
| `vdk` | 10.5G | `/navidata` |

**AOSP 路径不存在的部分**：guest 里没有 boot / recovery / ramdisk 分区，`skip_initramfs=1`，内核与 QNX 宿主侧共用。bootloader 也不在 guest 内。

## 恢复能力（重要）

``` 
/proc/cmdline:
console=ttyAMA0 ... androidboot.memcg=1 root=/dev/vda init=/init
androidboot.bootdevice=/dev/disk/system_b skip_initramfs=1
```

这决定了风险模型：

1. `skip_initramfs=1` → 没有 initramfs 阶段，内核直接挂 `root=/dev/vda`
2. `vda` 的 ext4 元数据一旦损坏 → 内核 mount root 失败 → **panic，没有 shell、没有 recovery、没有 fastboot**
3. root mount 失败发生在 init 之前，`mount_nfs.sh`（late_start）根本不会被执行 → **telnetd 这条救命通道同时失效**

所以「备份了整卷就能恢复」只有一半成立：

- **备份成立**：`dd if=/dev/block/vda of=vda.img bs=4194304` 已实测跑通 — 6G 用时 89s（72 MB/s），`e2fsck -fn` 全绿，`SHA256: 26cadc38e27c237c7b383c4bb96ab3955c47303f435f8226dc42c25bf681d205`
- **写回不成立**：设备上没有任何能执行写回的入口。`dd` 回写本身需要 root shell，而 root shell 依赖 init 跑到 `late_start`

唯一的外部写回通路是 **QNX 宿主侧**（hypervisor 的 `vda` 后端对应宿主文件系统上的一个镜像文件）或 9008/EDL。这两条都必须在动手前先验证可用。

镜像已双份落地并校验一致：设备 `/data/root-backup-20261129/vda.img`、本机 `root-backup/2026-11-29b/vda.img`（6,442,450,944 B，`sha256sum` 两边一致）。用途仅限离线分析、与 OTA 版本 diff。

风险分级：

| 操作 | 风险 | 说明 |
|---|---|---|
| 只读枚举、`dd` 读镜像 | 无 | 本记录全部操作 |
| `/oemdata` 写文件 | 无 | 独立分区，不进 init 关键路径 |
| remount `/system` 或 `/vendor` 为 rw | **不存在** | 块设备 `ro=1`，`remount,rw` 看似成功但写入一律 `EIO`，物理上改不了 |
| `dd` 回写 `vda` / `vdc` | **极高** | 写错即不可恢复（无写回通路） |

`ro` 标志实测：`vda=1`、`vdc=1`、`vdb=0`、`vdi=0`。详见
[`research/09`](../research/09-vendor-block-readonly-and-boot-harden-2026-11-29.md)。

当前交付保持在「零改 ro 分区」：`su` 在 `/oemdata/xbin/`，代价是要写全路径。

## 开机自动加固（持久）

既然后门那行改不了，就换个方向：用 `BOOT_COMPLETED` 应用在每次开机时把 iptables 规则重新加上。
可写分区里没有任何 `init` `exec` 钩子，这是唯一可行的持久化通道。

```bash
# 构建产物不入库（.gitignore 排除 *.apk），按 research/09 §4.3 自行构建；
# 也可以直接用现成产物：
adb install -r icar03-harden.apk
adb shell am start -n com.icar03.harden/.MainActivity
```

之后每次开机自动执行：

```sh
/system/bin/iptables -I INPUT -p tcp --dport 23 ! -i lo -j DROP
```

实机验收：重启后 `uptime=45.54s` 自动写入，外部连接 `TimeoutError`，本机
`/oemdata/xbin/su` 不受影响。源码在 `root/app/src/`，设计与坑位见 `research/09`。

> 注意它只关**网络侧**暴露。本机任意 App 仍可通过 `127.0.0.1:23` 拿 root ——
> telnetd 没有认证，这是厂商设计，`/vendor` 只读所以改不掉。

## 安全提示

出厂状态下，同一 WiFi 内任何人对车机 23 端口可直接 root。这不是本仓库引入的。

已由 `root/app/` 的开机自启应用持久化缓解（见上一节）。手动临时加固：

```bash
adb shell /oemdata/xbin/su -c "sh /oemdata/xbin/harden.sh"
# iptables -I INPUT -p tcp --dport 23 ! -i lo -j DROP
```

> 更干净的方案（当前不可用）：把 `mount_nfs.sh` 第 5 行改成
> `busybox telnetd -b 127.0.0.1 -l /system/bin/sh`。busybox 1.31.0 支持 `-b`，
> 实测只绑回环、外部 `ConnectionRefused`、回环仍 `uid=0`。但 `/vendor` 只读，
> 补丁只能留在 `root/app/mount_nfs.sh.patched` 备用。

## 目录

```
root/
├── src/su.c                      telnetd 桥接 su 客户端
├── tools/rsh.py                  root shell 客户端（Python，走 adb forward）
├── tools/harden.sh               关闭 23 端口的外部访问（一次性）
└── app/
    ├── src/com/icar03/harden/    BOOT_COMPLETED 开机自动加固
    ├── AndroidManifest.xml
    ├── mount_nfs.sh.patched      -b 127.0.0.1 补丁（未部署，vendor 只读）
    └── mount_nfs.sh.orig         厂商原始脚本，869 B
```

研究文档统一在 `../research/`，本文档的完整过程记录是 `research/08`。

## 排查过但否掉的方向

- **AOSP testkey 签名伪造系统 App**：平台证书是厂商自有 key，`sharedUserId=android.uid.system` 的 APK 签不出来
- **`com.mengbo.service`（uid 1000，导出 `MBService`）**：有 `RootCommand` 方法但内容是 `Runtime.exec("sh")`，`onBind` 抛异常、`onCreate` 后自杀、参数不可控，非提权入口
- **厂商 App 私钥残留**：`/system` `/vendor` `/data` 全盘搜 `*.pk8` / `*.jks` / `*testkey*`，无命中
- **内核 CVE**：无 vmlinux，拿不到符号偏移；已有等价 root，无收益
