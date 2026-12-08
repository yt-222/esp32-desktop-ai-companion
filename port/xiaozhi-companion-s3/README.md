# 小智固件移植（companion-s3 板级）

这份目录是**另一条路线**的产物：直接用 [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) v2.6.0 固件接小智官方云（xiaozhi.me），
替换掉我们自研的 `main/` 固件。两条路线互不影响：本仓库的 `main/` 仍是我们自己的固件。

## 状态（2026-12-08 更新：已绑定、已能对话）

| 项 | 状态 |
|---|---|
| IDF 6.0.1 安装 | `F:\espidf\esp-idf-v6.0.1`（国内镜像 20.9 MB/s，工具链在 `F:\espidf\espressif`） |
| 小智源码 | `F:\espidf\xiaozhi`（v2.6.0） |
| 板级 | `main/boards/companion-s3/`（本目录两个文件） |
| 注册 | `main/Kconfig.projbuild` 加 `BOARD_TYPE_COMPANION_S3`、`main/CMakeLists.txt` 加分支、`sdkconfig.defaults.companion` |
| 编译 | ✅ `xiaozhi.bin` = 0x25e700（2,483,968 B），app 分区余 40% |
| 烧录 | ✅ COM25，全部 `Hash of data verified`；启动 `SKU=companion-s3`、SH1106 驱动、Simplex 音频均正常 |
| 配网 | ✅ PC 连 `Xiaozhi-4FD9` 后 POST `http://192.168.4.1/submit`；设备拿 IP `192.168.1.111` |
| 绑定 | ✅ 激活码绑定成功，控制台显示「未命名智能体 在线 / 设备(1)」 |
| 唤醒 | ✅ `ASR UART rx … 'W'` → `ASR wake word detected` → `listening`（GPIO44，115200 8N1） |
| 对话 | ✅ `listening -> speaking -> listening` 多轮往返，喇叭有声音 |
| 灯带 | ✅ `led/companion_strip.cc`：WS2812B 7 颗 / GPIO18，随设备状态呼吸或闪烁 |
| 舵机 | ✅ `motion/companion_motion.cc`：双 SG90 / GPIO10+11，40 Hz 渲染，3°/tick 限速 |
| 待办 | 屏幕表情仍是 xiaozhi 自带表情；无语音关闭词；控制台角色仍是默认声线 |

## 状态 → 灯带 / 舵机

| 设备状态 | 灯带 | 舵机 |
|---|---|---|
| idle 待机 | 暖橙呼吸 2→120 / 6 s | 缓慢左右摆 pan 90±8°，点头 74±3° |
| connecting | 深蓝 400 ms 闪 | 回中，抬头 70° |
| listening 在听 | 绿呼吸 40→190 / 3 s | 微摆 pan 90±5°，抬头 66° |
| speaking 说话 | 暖白呼吸 110→210 / 1.5 s | 左右微摆 + 点头 74±7°，约 1.3 Hz |
| activating / starting | 青呼吸 20→120 / 2.5 s | 左右扫 90±12° |
| wifi 配网 | 蓝 500 ms 闪 | pan 80°，低头 82° |
| upgrading | 绿 120 ms 快闪 | 低头 62° |

颜色与节奏抄自自研固件（`main/motion.c`），两条路线观感一致。改色改 `main/led/companion_strip.cc` 里
`kWarmR/G/B`、`kGreenR/G/B`、`kWhiteR/G/B`；改幅度改 `main/motion/companion_motion.cc` 的 `switch` 分支。

## 怎么结束一轮对话

- **按 BOOT**（对话中）：`ToggleChatState()` 立刻停麦回 idle；
- **不说话**：约 10–12 秒后服务端判定无语音，`listening -> idle`；
- 原生**没有**语音关闭词。要"说一句就关"，需在 ASRPRO 里加一条命令词发 `STOP`，固件侧收到后调 `SetListeningMode(kIdle)`（未实现）。

## 改成自己的声音/模型

在 xiaozhi.me → 未命名智能体 → **配置** 里换角色、音色、语言模型；设备侧不用重烧。离线唤醒词不受影响（本板由 ASRPRO 负责）。

## 引脚（与自制载板一致，未改线）

```
INMP441   WS=GPIO5  SCK=GPIO4  DIN=GPIO6
MAX98357  DOUT=GPIO17 BCLK=GPIO15 LRCK=GPIO16
SH1106    SDA=GPIO8  SCL=GPIO9  128x64
ASRPRO    UART1 TX=GPIO43 RX=GPIO44 115200，命中后发 "WAKE"
BOOT      GPIO0
```

## 与官方固件的差异

- 关闭 WakeNet（`CONFIG_WAKE_WORD_DISABLED=y`），唤醒词由 ASRPRO 负责：`companion_s3.cc` 里 `asr_wake` 任务按字节匹配 `"WAKE"`，命中调 `Application::GetInstance().ToggleChatState()`（等价按一下 BOOT），带 1.5 s 冷却。
- 没有音量键/触摸键（硬件没接），只保留 BOOT。
- 输出采样率沿用 24 kHz（服务器下行格式），麦克风 16 kHz。

## 复现命令

```powershell
$env:IDF_PATH="F:\espidf\esp-idf-v6.0.1"; $env:IDF_TOOLS_PATH="F:\espidf\espressif"
$env:PATH="G:\Users\lzz\.espressif\tools\idf-python\3.11.2;" + $env:PATH   # 系统 python 是 3.9，IDF 6 要 3.10+
. "F:\espidf\esp-idf-v6.0.1\export.ps1"
cd F:\espidf\xiaozhi
$env:SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.defaults.companion"
$py="$env:IDF_PYTHON_ENV_PATH\Scripts\python.exe"
& $py "$env:IDF_PATH\tools\idf.py" set-target esp32s3
& $py "$env:IDF_PATH\tools\idf.py" build
& $py "$env:IDF_PATH\tools\idf.py" -p COM25 -b 921600 flash
```

## 想烧回自研固件

```powershell
cd F:\espidf\companion-build-src ; idf.py -p COM25 flash    # 该目录是自研固件的构建副本
```
