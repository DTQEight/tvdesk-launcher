# 创维 65G5D：拿到 root 之后做的四件系统级改造

> 前置条件：已经拿到**真 root**（见 [root.md](root.md)），`/` 可以 `mount(2)` 重挂 `rw`，
> 且这台机器没开 dm-verity/AVB，所以改 `/system` 是持久的。
> 全部在自有设备上完成（`1AA45_G5D` / `PPR1.180610.011.20241227`）。
>
> 除特别说明外，命令都在 **root 会话**里执行：
> `adb shell "toybox nc 127.0.0.1 2323"`（或 `telnet <电视IP> 2323`）。

## 0. 一页速查

| 目标 | 落地方式 | 回滚 |
| --- | --- | --- |
| 防 OTA 刷掉 root | `pm disable-user --user 0 com.coocaa.os.upgrade` | `pm enable com.coocaa.os.upgrade` |
| 去开机广告 | 三个 `bootanimation_*.zip` 换成纯黑 1920×1080 单帧动画 | 从 `system.img` 备份取回原 zip |
| TVDesk 系统级 | APK 放进 `/system/app/TVDesk/` | `rm -rf /system/app/TVDesk` 后重装 APK |
| 降内存 | 禁 `com.tianci.de` / `appstore` / `teampresent` | `pm enable <包名>` |
| 界面更跟手 | 三个 `settings ... animation_scale` 设为 0 | 改回 `1` |
| 挡掉投放/上报域名 | `/system/etc/hosts` 加 4 条 `hoisin` 记录 | 从 `hosts.orig` 恢复 |

---

## 1. 防 OTA 把 root 刷掉

### 为什么必须做

官方 OTA 是**整段替换 `/system`**，`/system/bin/su` 和 `/system/etc/init/rshd.rc` 会一起消失，
root 和开机自启的 root shell 当场清零。
（增量包会不会因为「我改过 `/system`」而校验失败，我没有实测，不做断言；
但**结果是确定的**：只要升级成功，root 一定没了。）

### 两条入口，都要堵

这台机器的升级入口有两条：

1. 应用 `com.coocaa.os.upgrade`（`/system/app/SystemUpgrade/SystemUpgrade.apk`）；
2. `bootintent.xml` 里的强制升级规则 —— 只要 `/data/ccos/force_upgrade` 文件存在，
   开机就跳 `android.settings.SYSTEM_UPGRADE.force`：

```xml
<home name="forceOta" action="android.settings.SYSTEM_UPGRADE.force">
    <file type="exists">/data/ccos/force_upgrade</file>
</home>
```

### 操作

```sh
pm disable-user --user 0 com.coocaa.os.upgrade
ls /data/ccos/force_upgrade        # 期望: No such file or directory
```

### 验证

```console
$ pm list packages -d
package:com.coocaa.os.upgrade
package:com.coocaa.teampresent
package:com.tianci.appstore
package:com.tianci.de
```

> 如实记录：`com.coocaa.os.upgrade` **出厂就处于 `disabled-user`**（第一次抓的 disabled 快照里就有它），
> 说明厂商平时并不靠这个 APK 升级；但它一旦被 `force_upgrade` 那条规则唤起就是真正的升级入口，
> 所以这里再显式禁一次，并且确认触发文件不存在。

### 回滚

```sh
pm enable com.coocaa.os.upgrade
```

升级成功后 root 会消失，需要按 [root.md](root.md) 重做一遍（大约 10 分钟）。

---

## 2. 彻底去掉开机广告

### 广告藏在哪

开机动画不是一张静态图，而是 `bootanimation` 播放的 zip：

```console
$ ls -l /system/media/bootanimation*.zip
-rw-r--r-- 1 root root 1465099 bootanimation.zip            # 通用
-rw-r--r-- 1 root root 4088003 bootanimation_Coocaa.zip     # 酷开品牌动画
-rw-r--r-- 1 root root 6839472 bootanimation_Skyworth.zip   # 创维品牌动画
```

播放者是一个 init 服务，默认 `disabled`、由属性触发：

```text
# /system/etc/init/SkyBootAnimation.rc
service adbootanim /system/bin/bootanimation
    class core
    user graphics
    group graphics audio input system
    disabled
    oneshot
```

### 为什么不直接把动画删掉

删掉后 `bootanimation` 找不到资源，表现是黑屏几秒 —— 和「换黑图」效果一样，
但会往 logcat 里刷一段错误，且以后想换回品牌动画还得重新拿文件。
所以选择**同名替换**：保留文件名、换内容，行为最可控。

### 做法：自制 1920×1080 纯黑单帧动画

`desc.txt` 格式（分辨率 / 帧率 / 分段）：

```text
1920 1080 10
p 1 0 part0
```

`part0/000.png` 是一张全黑 1920×1080 PNG（约 10 KB）。
在 Windows 上生成并打包（**必须用 NoCompression / stored**，AOSP 的 bootanimation
历来按 stored 读取帧，deflate 有读不出来的风险）：

```powershell
# 1) 造黑帧
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force -Path "$w\part0" | Out-Null
$bmp = New-Object System.Drawing.Bitmap 1920,1080
$g = [System.Drawing.Graphics]::FromImage($bmp); $g.Clear([System.Drawing.Color]::Black); $g.Dispose()
$bmp.Save("$w\part0\000.png", [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
[System.IO.File]::WriteAllText("$w\desc.txt", "1920 1080 10`np 1 0 part0`n", [System.Text.Encoding]::ASCII)

# 2) 打包（stored）
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
  $w, "$w.zip", [System.IO.Compression.CompressionLevel]::NoCompression, $false)
```

### 安装（root 会话内）

```sh
/data/local/tmp/rwmount
cp /data/local/tmp/ba_black.zip /system/media/bootanimation.zip
cp /data/local/tmp/ba_black.zip /system/media/bootanimation_Coocaa.zip
cp /data/local/tmp/ba_black.zip /system/media/bootanimation_Skyworth.zip
sync
/data/local/tmp/romount
```

### 验证

```console
$ ls -l /system/media/bootanimation*.zip
-rw-r--r-- 1 root root 10394 bootanimation.zip
-rw-r--r-- 1 root root 10394 bootanimation_Coocaa.zip
-rw-r--r-- 1 root root 10394 bootanimation_Skyworth.zip

$ md5sum /system/media/bootanimation*.zip
4f7315bab9e3afbf06ad3f46ef510d4c  bootanimation.zip
4f7315bab9e3afbf06ad3f46ef510d4c  bootanimation_Coocaa.zip
4f7315bab9e3afbf06ad3f46ef510d4c  bootanimation_Skyworth.zip
```

三个文件同 md5 = 无论哪条路径被选中，播的都是黑屏。

### 没动的地方（有意）

- `logo` 分区、`/system/media/bootfile_*.raw`、`logo_*.raw`：那是 **bootloader 阶段**的厂商 logo，
  动它有变砖风险，收益只有一个静态图；
- `/system/etc/init/SkyBootAnimation.rc`：服务本身留着，只是它播的内容不再是广告。

---

## 3. 让 TVDesk 变成系统应用

### 做法

```sh
/data/local/tmp/rwmount
mkdir -p /system/app/TVDesk
APK=$(ls /data/app/com.gathin.tvhome-*/base.apk | head -1)
cat "$APK" > /system/app/TVDesk/TVDesk.apk
chown 0:0 /system/app/TVDesk/TVDesk.apk
chmod 0644 /system/app/TVDesk/TVDesk.apk
chmod 0755 /system/app/TVDesk
sync
/data/local/tmp/romount
```

重启后确认：

```console
$ dumpsys package com.gathin.tvhome | grep -E 'flags=|codePath'
    flags=[ SYSTEM HAS_CODE ALLOW_CLEAR_USER_DATA UPDATED_SYSTEM_APP ]
    codePath=/data/app/com.gathin.tvhome-QfddJXraXsjFMfh-olmdvA==
    codePath=/system/app/TVDesk
```

### 怎么理解这个状态

- `SYSTEM`：PMS 认定它是系统应用，底座在 `/system/app/TVDesk`；
- `UPDATED_SYSTEM_APP`：当前正在跑的是 `/data/app` 里的「更新副本」（因为装系统版之前
  已经用 `adb install` 装过同一个 APK，PMS 把数据版当成系统版的更新）；
- 实际收益：**设置里"卸载"最多只能卸载更新、退回系统版本**，清数据也不会把应用弄丢；
  `pm uninstall` 之后系统版仍在。

### 为什么放 `/system/app` 而不是 `/system/priv-app`

`priv-app` 附带 privileged 权限白名单（`/system/etc/permissions/privapp-permissions-*.xml`），
TVDesk 不是平台签名、也没有白名单，放进去只会在开机时刷权限拒绝日志，没有额外收益。

### 升级与回滚

| 目的 | 做法 |
| --- | --- |
| 更新应用（保留数据） | `adb install -r TVDesk-new.apk`（覆盖 `/data/app` 的更新副本） |
| 更新系统底座 | 重做上面那段 `cat > /system/app/TVDesk/TVDesk.apk` |
| 彻底撤掉 | `rm -rf /system/app/TVDesk` 后重启，再 `adb install` 装回普通应用 |

APK 原件建议留一份在仓库之外（本次留的是 12 MB 的 `com.gathin.tvhome-2.5.apk`）。

---

## 4. 降低常驻内存

### 先看谁在吃内存

```console
$ ps -A -o RSS,USER,NAME | sort -n -r | head -12
169556 system       system_server
166848 u0_a29       com.gathin.tvhome
156832 system       com.coocaa.os.service
141428 system       com.tianci.system
138604 system       com.skyworth.angel.voice
115228 root         zygote
107452 system       com.skyworth.tv
104684 system       com.coocaa.tvpi
```

### 禁掉的四个

| 包 | 原 RSS | 是什么 | 判断 |
| --- | --- | --- | --- |
| `com.tianci.de`（含 `:TianciDaemons`） | ~218 MB | 酷开统计/大数据守护 | 不影响播放，禁 |
| `com.coocaa.teampresent` | 84 MB | 会议投屏 | 家用场景用不到，禁 |
| `com.tianci.appstore` | 92 MB | 应用商店 | 装应用改走 `adb install`，禁 |
| `com.coocaa.os.upgrade` | — | 系统升级 | 第 1 节顺带禁 |

```sh
pm disable-user --user 0 com.tianci.de
pm disable-user --user 0 com.coocaa.teampresent
pm disable-user --user 0 com.tianci.appstore
```

保留的：`com.skyworth.angel.voice`（语音遥控）、`com.coocaa.tvpi` + `:channel`、
`com.skyworth.smartcast`（投屏）、`com.tianci.system`（开机规则/provider，禁了会掉桌面）。

### 验证

```console
$ ps -A -o NAME | grep -E 'com.tianci.de|appstore|teampresent' | wc -l
0
```

### 关于「省了多少内存」的实话

四个进程合计约 **390 MB RSS** 确实不再驻留，但 `MemAvailable` 并没有等比例变多：

| 时点 | MemAvailable |
| --- | --- |
| 改造前（刚拉完 3.1 GB 分区镜像，page cache 虚高） | 1,314 MB |
| 改造后（重启 4 分钟、稳态） | 1,256 ~ 1,270 MB |

这台机器总共 **2 GB**，稳态可用本来就有 1.2 GB 上下，并不紧张。
所以这次改造的真实收益是**后台进程数、唤醒次数、CPU 抢占变少**（冷启动和切源更稳），
而不是"凭空多出几百兆可用内存"。把这条写清楚，比报一个好看的数字更有用。

### 回滚

```sh
pm enable com.tianci.de
pm enable com.coocaa.teampresent
pm enable com.tianci.appstore
```

---

## 5. 改完之后这台设备上的所有改动

截至 2026-12-15，`/system` 上一共五处改动（其余都在「禁用包」这个可逆状态里）：

| 位置 | 改动 | 回滚方式 |
| --- | --- | --- |
| `/system/bin/su` | setuid root 的 su（4755） | `rm`（需 root 会话） |
| `/system/etc/init/rshd.rc` | 开机自启 root shell | `rm` + 重启 |
| `/system/app/TVDesk/TVDesk.apk` | TVDesk 系统底座 | `rm -rf` + 重装 |
| `/system/media/bootanimation*.zip` ×3 | 纯黑开机动画 | 从 `system.img` 备份取回 |
| `/system/etc/hosts` | 屏蔽 4 个酷开投放/上报域名 | `cp /data/local/tmp/hosts.orig /system/etc/hosts` |
| 四个包 `disabled-user` | 见上 | `pm enable` |

另外两项只在 `settings` 里（不在 `/system`，随时可改回）：三个动画缩放 = 0。

恢复原厂状态最快的路径：直接刷回备份里的 `system.img`（会连 root 一起带回），
见备份目录里的 `partition-map.txt`。

---

## 6. 界面加速与广告域名

### 6.1 关掉三个动画缩放（不需要 root）

电视 SoC 本来就慢，系统动画占了相当一部分「卡顿感」。全部设为 0：

```sh
adb shell "settings put global window_animation_scale 0"
adb shell "settings put global transition_animation_scale 0"
adb shell "settings put global animator_duration_scale 0"
```

回滚：把三个值改回 `1`。

> 副作用：动画消失后界面切换是「瞬切」，有人会觉得生硬。这不是性能提升，是省掉了等待感，
> 真实帧率没变 —— 但在这类低端 SoC 上体感差别很明显。

### 6.2 屏蔽酷开广告 / 数据上报域名

**先找证据再动手**。把 `com.coocaa.aigc.home` 的 `classes*.dex` 抽出来跑 `strings`，
统计出现频次最高的域名：

```console
$ strings classes*.dex | grep -Eo '[a-z0-9][a-z0-9.-]+\.(com|cn|net|tv|io|org)' \
    | sort | uniq -c | sort -rn | head -12
    303 com.ccos.cooui.net
    145 io.net
     76 com.skyworth.tv
     30 com.ccos.cooui.com
     20 webapp.skysrt.com
     12 hoisin.coocaa.com
     11 com.ccos.aios.voice.page.net
     10 myqcloud.com
      9 wx.coocaa.com
```

结论有两条，都很重要：

1. **没有第三方广告 SDK** —— 搜 `gdt|csj|bytedance|kangle|kuaishou|umeng|applovin|mintegral`
   零命中。广告是酷开自己投放的，走自家域名；
2. 域名分三类：`skysrt.com` / `v-play.coocaa.com`（内容与播放）、`ccos.cooui.net`（UI 框架）、
   `hoisin.coocaa.com` 系列（**投放与数据上报**）。只挡第三类，前两类不能碰。

写入 `/system/etc/hosts`（先备份）：

```sh
# (root) 备份并写入
cp /system/etc/hosts /data/local/tmp/hosts.orig
cat > /system/etc/hosts <<'EOF'
127.0.0.1       localhost
::1             ip6-localhost

127.0.0.1 hoisin.coocaa.com
127.0.0.1 data-hoisin.coocaa.com
127.0.0.1 beta-data-hoisin.coocaa.com
127.0.0.1 beta-res.hoisin.coocaatv.com
EOF
chmod 0644 /system/etc/hosts && chown 0:0 /system/etc/hosts
sync
```

### 6.3 验证与回滚

```console
$ adb shell "cat /system/etc/hosts"
127.0.0.1       localhost
::1             ip6-localhost
127.0.0.1 hoisin.coocaa.com
...
```

回滚一条命令：

```sh
cp /data/local/tmp/hosts.orig /system/etc/hosts && sync && reboot
```

> 老实说：开机广告的载体是第 2 节那两个 `bootanimation` zip，换黑之后就已经没有了；
> hosts 这一层挡的是**残留的数据上报**（广告曝光/行为统计），体感上不会有变化，
> 但能减少后台请求。别指望它「关掉某个 App 里的广告位」—— 那需要改 App 本身。

---

## 7. 一条命令验完

```sh
adb shell "pm list packages -d; \
  ls -l /system/media/bootanimation*.zip; \
  dumpsys package com.gathin.tvhome | grep -E 'flags='; \
  getprop init.svc.rshd; \
  dumpsys window | grep mCurrentFocus"
```

期望：

```text
四个 disabled 包
三个 10394 字节的 bootanimation zip
flags 含 SYSTEM / UPDATED_SYSTEM_APP
running（root shell 自启）
mCurrentFocus=com.gathin.tvhome/.MainActivity
```

---

## 8. 注意事项

- **开机黑屏 ≠ 开机失败**：动画被换成纯黑是设计如此，判断开机是否成功看 `mCurrentFocus`
  或 `getprop sys.boot_completed`。
- **U 盘强刷 / 官方整包升级会覆盖一切**：`/system` 被重写，root 与本文所有改动全部消失，
  需要按 [root.md](root.md) 重做。
- **每次改 `/system` 都要 `sync` 再 `romount`**，别只 `sync` 后直接拔电。
- **禁用系统包是"可逆但要谨慎"的操作**：`com.tianci.system`、`com.coocaa.os.service`
  这类核心包不要动，禁错了表现是开机卡住或桌面起不来，只能靠 adb 救。
