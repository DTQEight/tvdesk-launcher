# 重刷之后的恢复清单

> 用在哪：刷回原厂固件、官方 OTA 升级、`system.img` 被还原、或者只是发现 root 没了。
> 全部命令都在**电视**上执行；标注 `(root)` 的必须有真 root 会话。
> 细节出处：[root.md](root.md) / [system-tweaks.md](system-tweaks.md)。

## 0. 先分清是哪种情况

| 现象 | 属于 | 从哪一节开始 |
| --- | --- | --- |
| 桌面还在、`adb shell` 能用，但 `getprop init.svc.rshd` 为空 | 只是 root 丢了 | 第 1 节 |
| 桌面回到酷开首页、装的 App 全没了 | 整机重刷 / 恢复出厂 | 第 1、2 节 |
| 卡 logo / 进不去系统 | 分区损坏 | 第 5 节（写回镜像） |

## 1. 恢复 root

前置：ADB 已开（设置里或出厂默认）、PC 端 `adb devices` 能看到设备。

```sh
# 1.1 拿回工具（从仓库或备份取，编译命令见 tools/rootchain/README.md）
adb push rwmount romount su /data/local/tmp/
adb shell "chmod 755 /data/local/tmp/rwmount /data/local/tmp/romount /data/local/tmp/su"

# 1.2 挂 rw
adb shell "/data/local/tmp/rwmount"

# 1.3 装 su + 开机自启服务（root 会话内）
adb shell "toybox nc 127.0.0.1 2323"   # 若已有 root 才能这么进；全新刷机走下面的注入链
```

全新刷机时还没有 root，必须先重跑注入链（`tools/rootchain/`）：
V7 provider `chmod` → V8 换 `libmmkv.so` 拿 uid 1000 → V9 `cmdexecutor` 拿 root。
拿到 root 会话后再执行：

```sh
cp /data/local/tmp/su /system/bin/su
chown 0:0 /system/bin/su
chmod 4755 /system/bin/su
cat > /system/etc/init/rshd.rc <<'EOF'
service rshd /system/bin/toybox netcat -p 2323 -L /system/bin/sh -i
    class late_start
    user root
    group root system
    seclabel u:r:shell:s0
EOF
chmod 0644 /system/etc/init/rshd.rc
sync
/data/local/tmp/romount
reboot
```

验证（重启后）：

```console
$ adb shell "getprop init.svc.rshd"        # running
$ adb shell "echo id | toybox nc 127.0.0.1 2323" | grep uid=0   # uid=0(root) ...
```

## 2. 恢复系统级改造（可选，按需）

```sh
# 2.1 /system 改回可写
/data/local/tmp/rwmount
```

| 项目 | 命令 | 出处 |
| --- | --- | --- |
| TVDesk 系统应用 | `mkdir -p /system/app/TVDesk` + `cat base.apk > /system/app/TVDesk/TVDesk.apk` + `chmod 0644` + `chown 0:0` | system-tweaks.md §3 |
| 纯黑开机动画 | 三个 `bootanimation*.zip` 覆盖 | system-tweaks.md §2 |
| 屏蔽广告域名 | `cp hosts.new /system/etc/hosts` | system-tweaks.md §6 |
| 挂回只读 | `sync; /data/local/tmp/romount` | — |

```sh
# 2.2 关掉三个动画缩放（不需要 root）
adb shell "settings put global window_animation_scale 0"
adb shell "settings put global transition_animation_scale 0"
adb shell "settings put global animator_duration_scale 0"

# 2.3 重新禁用四个包（不需要 root）
adb shell "pm disable-user --user 0 com.coocaa.os.upgrade"
adb shell "pm disable-user --user 0 com.tianci.de"
adb shell "pm disable-user --user 0 com.tianci.appstore"
adb shell "pm disable-user --user 0 com.coocaa.teampresent"
```

> 固件版本不同，包名可能变。先 `pm list packages | grep -iE 'upgrade|tianci|appstore'` 核对。

## 3. 恢复 HA 侧

1. `config/scripts/tv_rootcheck.py` 与 `wake_tv.py` 同目录；
2. `config/tv-rootcheck-snippet.yaml` 里的两段分别并入 `configuration.yaml` / `automations.yaml`；
3. 重启 HA，确认出现 `binary_sensor.tv_root`，状态为 `on`。

**顺手检查 IP**：`wake_tv.py` 默认 `TV_ADB_HOST=192.168.31.123`，实际这台电视现在是
`192.168.31.124`（DHCP 变过）。建议在路由器给电视 MAC 做静态绑定，否则重刷/换网络后
HA 会静默失联 —— 这也是 root 检测脚本能提前发现的坑。

## 4. 一次跑完的校验

```sh
adb shell "getprop init.svc.rshd; \
  ls -l /system/bin/su /system/app/TVDesk/TVDesk.apk; \
  head -6 /system/etc/hosts; \
  settings get global animator_duration_scale; \
  pm list packages -d; \
  dumpsys window | grep mCurrentFocus"
```

期望：`running`、两个文件都在、hosts 里有四条 `hoisin` 记录、`0`、四个 disabled 包、
`mCurrentFocus=com.gathin.tvhome/.MainActivity`。

## 5. 真的砖了：写回镜像

镜像与对照表在备份目录（`bk/*.img` + `partition-map.txt`），校验：

```powershell
Get-FileHash .\bk\system.img -Algorithm MD5   # 与 bk\md5.txt 对照
```

写回（必须真 root 会话，`bs=1048576` 不能写 `1M`，toybox 的 dd 不认）：

```sh
dd if=/sdcard/system.img of=/dev/block/system bs=1048576
sync
reboot
```

最坏情况（连 ADB 都没了）：U 盘强刷官方整包 → 回到出厂 → 从第 1 节重来。

## 6. 恢复完别忘了

- [ ] `getprop init.svc.rshd` = `running`
- [ ] `echo id | toybox nc 127.0.0.1 2323` 里有 `uid=0(root)`
- [ ] `/` 已挂回 `ro`（`mount | grep ' / '`）
- [ ] TVDesk 是系统应用（`flags` 含 `SYSTEM`）
- [ ] 四个包仍是 `disabled-user`
- [ ] HA 里 `binary_sensor.tv_root` = `on`
- [ ] 重新做一份分区备份（改过的 `/system` 与旧备份不一致了）
