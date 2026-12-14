# 创维 65G5D 卡黑屏遮罩：完整排查过程

> 记录日期 2026-12-14 · 设备 创维 65G5D（`1AA45_G5D`，Android 9 / SDK 28）
> 现象：HA / 语音助手通过 ADB 唤醒电视后，屏幕全黑，但系统一切"正常"

判据速查见 [README.md](README.md)，这里记录为什么得出那些结论。

---

## 一、现象

家庭自动化链路：MQTT `tv001` → `shell_command.tv_wake` → `wake_tv.py wake` → ADB 连电视。

触发唤醒后：

- 电视能从待机"起来"，ADB 也一直在线
- 但屏幕是纯黑的，看不到桌面
- 用遥控器再按一次主页/电源，画面才出来

也就是说：**开机成功了，只是没跳到桌面**。

---

## 二、第一轮取证：把遮罩误判成"假开机"

初查时电视正好处于"用户用遥控器开过、但屏幕黑"的状态，采集到：

```
mWakefulness=Awake
Display Power: state=ON
mScreenState=ON
mCurrentFocus=Window{... com.tianci.system/com.tianci.uiservice.WakeLockActivity}
```

当时理解为"电源和屏幕都亮了，只是界面停在遮罩"，于是执行：

```sh
am start -n com.gathin.tvhome/.MainActivity
```

前台立刻变成 `com.gathin.tvhome/.MainActivity`，画面也确实出来了。

**这个结论只对了一半。** 画面之所以出来，是因为面板当时本来就亮着（遥控器开机留下的状态），
`am start` 只是把前台切走。面板不亮的时候，`am start` 完全无效。

---

## 三、第一次改错：用 `mWakefulness` 判待机

基于"遮罩 = 假开机"的判断，把 `is_standby()` 从"前台是否 `WakeLockActivity`"改成
"`mWakefulness` 是否为 `Asleep`/`Dozing`"：

```python
# 错误的写法
def is_standby(device):
    power = device.shell("dumpsys power | grep mWakefulness=")
    return "Asleep" in power or "Dozing" in power
```

**这台电视待机时 `mWakefulness` 仍然是 `Awake`**，所以这个判定恒为 `False`，`wake` 分支再也不会
按电源键，只剩 `am start`。结果：唤醒后必然黑屏。

> 教训：改判定条件之前，必须先在"两种真实状态"下各采一次数据，不能拿单侧样本推断。

---

## 四、第二轮取证：三个伪信号全部失效

把电视置于待机（`input keyevent 26`）后重新采集，和亮屏状态逐项对比：

| 信号 | 亮屏 | 待机 | 结论 |
| --- | --- | --- | --- |
| `mWakefulness` | `Awake` | `Awake` | 不变 |
| `Display Power: state` | `ON` | `ON` | 不变 |
| `mScreenState` / `mState` | `ON` | `ON` | 不变 |
| `mHoldingDisplaySuspendBlocker` | `true` | `true` | 不变 |
| `mCurrentFocus` | `SkyTVMainActivity` | `WakeLockActivity` | **变化** |

另外查到：`mKeyguardDrawComplete=true` 但 `deviceHasKeyguard=false`、`lockscreen.disabled=1`、
`screensaver_enabled=0`、`mDreamingLockscreen=false` —— 锁屏、屏保、dream 都排除了。

结论：**面板开/关由电视自己的 MCU 独立控制，Android 侧没有任何可读信号**，只有前台 Activity 能间接反映。

---

## 五、第二次改错：以为 `am start` 能点亮

第二轮里试过"待机状态下只发 `am start`"，前台确实从 `WakeLockActivity` 变成了
`com.gathin.tvhome/.MainActivity`，于是判断"不需要电源键也能亮"。

于是把 `wake` 改成完全不按电源键、只 `am start`。实际结果：**屏幕依旧是黑的，还把用户正在看的
直播关掉了**（`sleep` 是有效的，`wake` 不亮）。

对照实验才清楚两者的分工：

| 场景 | `am start` | `keyevent 26` |
| --- | --- | --- |
| 面板已亮、卡在遮罩 | ✅ 能切回桌面 | 反而会关屏 |
| 面板已熄（真待机） | ❌ 只改前台，屏仍黑 | ✅ 点亮 |
| 断电 / 深度待机 | ❌ | ❌ 需遥控器 |

`am start` 改的是 Activity 栈，`keyevent 26` 走的是电视的电源通道 —— 两者不能互相替代。

---

## 六、顺带发现的第二个隐患：三个 HOME 候选

排查过程中发现 `cmd package query-activities -c android.intent.category.HOME` 返回三个入口，
全部 `isDefault=true`，且 `preferred-activities` 里没有 HOME 偏好记录：

| 包 | 路径 | 说明 |
| --- | --- | --- |
| `com.example.android.home/.Home` | `/system/app/Home/Home.apk` | 系统自带 AOSP 空壳桌面 |
| `com.luncher.launcher/.home.HomeActivity` | `/data/app/...` v0.2.0 | 第三方 |
| `com.gathin.tvhome/.MainActivity` | `/data/app/...` v2.5 | 实际在用的桌面 |

没有明确默认值时，系统在某些唤醒路径上可能解析到空壳桌面，表现同样是黑屏。用一条命令锁死：

```sh
cmd package set-home-activity com.gathin.tvhome/.MainActivity
```

执行后 `resolve-activity` 稳定返回 `com.gathin.tvhome/.MainActivity`。

---

## 七、最终实现

`wake_tv.py` 的核心部分（部署在 HA 容器的 `/config/scripts/wake_tv.py`）：

```python
HOME_ACTIVITY = "com.gathin.tvhome/.MainActivity"


def is_standby(device):
    """前台是 WakeLockActivity 即为待机（含面板亮但卡在黑屏遮罩）。"""
    focus = device.shell("dumpsys window | grep mCurrentFocus")
    return "WakeLockActivity" in focus


def wake_up(device):
    """按电源键唤醒，仍卡遮罩就再按一次，最后 am start 兜底切前台。"""
    device.shell("input keyevent 26")
    time.sleep(2.5)
    if not is_standby(device):
        return "SENT_WAKE"
    device.shell("input keyevent 26")
    time.sleep(2.5)
    if not is_standby(device):
        return "SENT_WAKE"
    started = device.shell("am start -n %s" % HOME_ACTIVITY)
    if "Error" in started:
        device.shell("input keyevent 3")
    return "SENT_WAKE_OVERLAY"


def sleep(device):
    if is_standby(device):
        return "ALREADY_STANDBY"
    device.shell("input keyevent 26")
    return "SENT_SLEEP"
```

三段式的理由：

1. 第一次 `26` —— 覆盖最常见的"面板熄灭"场景
2. 第二次 `26` —— 覆盖第一次只是把状态切换了一下、面板仍未亮的情况
3. `am start` —— 只在面板已经亮但仍停在遮罩时生效，作最后一层兜底

`state` 子命令保持输出 `STANDBY` / `AWAKE`，`command_line` 开关的状态追踪不用改。

---

## 八、验证记录

三次真实链路测试（都是先置为待机，再走脚本唤醒）：

| # | 前置状态 | `state` | `wake` 输出 | 唤醒后 | 结果 |
| --- | --- | --- | --- | --- | --- |
| 1 | 遥控器置待机 | `STANDBY` | `SENT_WAKE` | `AWAKE`，前台 `MainActivity` | ✅ 画面恢复 |
| 2 | 脚本 `sleep` 后 | `STANDBY` | `SENT_WAKE` | `AWAKE`，前台 `SkyTVMainActivity` | ✅ 回到上次看的直播 |
| 3 | 桌面状态 `sleep` | `STANDBY` | — | 前台 `WakeLockActivity` | ✅ 待机正常 |

三次都走的是第一分支（一次 `26` 就成功），没有再触发二次按键或 `am start` 兜底，说明主路径是通的。

---

## 九、可迁移的教训

1. **判据必须双侧采样**：亮屏、待机各测一次，只有出现差异的信号才能用。这台机器前四个信号全部无效。
2. **前台 Activity 是可靠的弱信号**：在系统主题定制深的国产电视上，电源/显示状态常被厂商接管，
   但 `mCurrentFocus` 仍然如实反映用户能看到什么。
3. **区分"改前台"和"点面板"**：`am start` 属于前者，`keyevent 26` 属于后者。任何"唤醒"逻辑都要先解决面板，
   再解决界面。
4. **多 HOME 候选是黑屏的常见原因**：用 `cmd package set-home-activity` 显式定死，比依赖系统挑更稳。

---

## 十、未验证项

- 断电冷启动后 ADB 是否仍可用（本次未测；不可用则只能遥控器）
- 长时间待机（数小时以上）后唤醒是否仍在第一分支成功
- 同型号其他固件版本的判据是否一致
