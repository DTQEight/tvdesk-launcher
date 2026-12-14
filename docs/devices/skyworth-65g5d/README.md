# 创维 65G5D：ADB 唤醒后卡在黑屏遮罩

用 ADB 给这台电视开机时，画面会停在纯黑的 `WakeLockActivity` 上：电源已经"开"了，系统报告
`mWakefulness=Awake`、`mScreenState=ON`，但屏幕是黑的，必须再按一次遥控器主页/电源才出画面。

这个目录记录判据、按键实测结果和最终实现。完整排查过程（含两次错误假设）见
[standby-black-screen.md](standby-black-screen.md)。

权限侧另有一篇：[root.md](root.md) —— 2026-12-14 从 system(1000) 打通到
**uid 0 + 全 capability**，并把 root shell 做成开机自启（`/system` 可重挂 rw，机器没开 verity）。
拿到 root 之后的落地改造记在 [system-tweaks.md](system-tweaks.md)：防 OTA、去开机广告、
TVDesk 系统化、降常驻内存。
一旦刷机或升级把 root 弄丢了，照 [restore.md](restore.md) 一步步恢复。

## 设备基线

| 项 | 值 |
| --- | --- |
| 型号 / 主板 | 创维 65G5D（`1AA45_G5D` / `skyT963_8A001_P31`，Amlogic T963） |
| 固件 | `PPR1.180610.011.20241227`，Android 9 / SDK 28 |
| 系统组件 | `com.tianci.system` 9.4.100.2024122020 |
| 桌面 | `com.gathin.tvhome` 2.5；另有 `com.example.android.home`（系统自带空壳）与 `com.luncher.launcher` 也声明 HOME |
| 待机界面 | `com.tianci.system/com.tianci.uiservice.WakeLockActivity` |
| 网络 ADB | `192.168.31.124:5555`（IP 会漂，按 `arp -a` 重新确认） |

## 一句话结论

这台机器的"待机"是面板独立关闭，Android 完全感知不到。**只有前台 Activity 能反映真实状态**；
点亮必须靠 `input keyevent 26`，`am start` 只能切前台、点不亮已熄灭的面板。

## 判据

同一台机器在"亮屏"和"待机黑屏"两种状态下的实测值：

| 信号 | 亮屏 | 待机 / 黑屏 | 可否用于判定 |
| --- | --- | --- | --- |
| `mWakefulness` | `Awake` | `Awake` | ❌ 不变化 |
| `Display Power: state` | `ON` | `ON` | ❌ 不变化 |
| `mScreenState` / `mState` | `ON` | `ON` | ❌ 不变化 |
| `mHoldingDisplaySuspendBlocker` | `true` | `true` | ❌ 不变化 |
| 前台 Activity | `SkyTVMainActivity` / `MainActivity` | `WakeLockActivity` | ✅ 唯一可靠 |

```sh
TV_HOST=192.168.31.124 tools/tv.py 'dumpsys window | grep mCurrentFocus'
```

## 按键与命令实测

| 手段 | 结果 |
| --- | --- |
| `input keyevent 26`（POWER） | ✅ 待机 ↔ 点亮，唯一有效的方式 |
| `input keyevent 224`（WAKEUP） | ❌ 无任何反应 |
| `input keyevent 177`（TV_POWER） | ❌ 无任何反应 |
| `am start -n com.gathin.tvhome/.MainActivity` | ⚠️ 只改前台 Activity；面板已熄灭时屏幕仍是黑的 |
| `am start ...WakeLockActivity` | ❌ `not exported from uid 1000`，被权限拒绝 |
| `input keyevent 25`（音量） | ✅ 正常，说明 input 通道本身没坏 |

`am start` 唯一有效的场景是**面板已经亮着、只是卡在遮罩上** —— 这时它能把前台切回桌面。
用遥控器开机再遇到黑屏，就属于这种，`am start` 可以救。

## 命令

```sh
# 判断当前是不是待机/黑屏（是则输出 WakeLockActivity）
TV_HOST=192.168.31.124 tools/tv.py 'dumpsys window | grep mCurrentFocus'

# 点亮
TV_HOST=192.168.31.124 tools/tv.py 'input keyevent 26'

# 待机
TV_HOST=192.168.31.124 tools/tv.py 'input keyevent 26'

# 卡在遮罩但面板已亮时，补跳桌面
TV_HOST=192.168.31.124 tools/tv.py 'am start -n com.gathin.tvhome/.MainActivity'

# 消除多桌面歧义（三个包都声明了 HOME）
TV_HOST=192.168.31.124 tools/tv.py 'cmd package set-home-activity com.gathin.tvhome/.MainActivity'
```

## 限制

- 面板开/关由电视自己的 MCU 控制，Android 侧无对应接口可读，所以"到底亮没亮"只能靠人眼或
  渐进式重试确认。
- 电视断电或深度待机后 ADB 不可达，此时只能靠遥控器，软件层无解。
- 以上结论只覆盖本机这一版固件；同型号不同固件未必相同，换机后需要重新验证判据。
