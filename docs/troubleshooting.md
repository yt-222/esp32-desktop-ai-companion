# 排错手册

按"现象 → 先查什么 → 根因"组织。所有命令都在仓库根目录执行。

## 串口与烧录

**烧录报 `"cmake" must be available on the PATH`**
用 `AGENTS.md` §2 的环境脚本，把 `G:\Users\lzz\.espressif\tools\cmake\3.24.0\bin` 放进 PATH。

**烧录后行为没变**
先确认烧的是新固件：启动日志里的 `ELF file SHA256` 要等于 `build/companion_uart_probe.bin` 偏移 `0xB0` 处的 32 字节。**不要看 `Compile time`**，那是陈旧字符串。

**打开串口就复位**
`COM25` 是 USB-Serial-JTAG，打开端口会触发 `rst:0x15 (USB_UART_CHIP_RESET)`，属正常。想抓复位后的第一秒日志，用 `tools/boot_log.py`（先开串口再 DTR/RTS 复位）。

**监听一直没反应**
先确认脚本打印了 `LISTENER_READY`；再确认 ASRPRO 真的发出了 `WAKE`（日志里应有 `57 41 4b 45`）。没有 `WAKE` 说明是唤醒词没识别，与固件无关。

## 录音与识别

**必须贴着麦克风说话才有反应**
VAD 自适应阈值没跟上。检查日志里 `noise=` 与 `start_rms=`：起声阈值应随噪声底变化（安静房间约 22–33）。若 `start_rms` 恒为 100，说明噪声底被瞬态播种污染——重启一次再试，仍异常则回到 `PROJECT_MEMORY.md` §10 第 8 条。

**每轮都录满 15 s**
房间持续有人说话，VAD 一直被维持阈值续命。日志特征：`Maximum recording duration reached`。临时办法是换安静环境；根治是"说完即停"（路线图）。

**识别出一堆旁人对话**
说明处于常听模式（`COMPANION_ALWAYS_LISTEN=y`）。当前默认已关闭：只有 `WAKE` 之后才开麦。若确实开着，改成 n 重新编译。

**识别文本对，但回答驴唇不对马嘴**
先看 `Cloud heard:` 里是否混入了前一句（合并转写）。称呼过滤会裁剪名字之前的内容，若仍异常，检查 `Trimmed N bytes` 日志是否存在。

## 播放

**完全没声音**
1. 看有没有 `TTS open: free heap …`：没有说明前面就失败了；
2. 出现 `mbedtls_ssl_setup returned -0x7F00` → 同一时刻开了两条 TLS，检查是否把句子队列改回了并发合成；
3. `speaker_init` 失败会打 `speaker: cannot create I2S1 channel`；
4. 硬件：SD 脚有没有接 3V3、OUT+/OUT− 是否接喇叭（不能一端接地）。

**声音断断续续 / 沙沙声**
- 断续：TTS 预缓冲不足或 DMA 太小（`dma_desc_num=16`、`dma_frame_num=1024`）；
- 沙沙：**功放供电跌落**，改独立 5V 并加 470 µF/0.1 µF。数字静音与 1 kHz 正弦干净、只有大声说话才沙，基本就是这个问题。

**自己说完它又接一句**
播放尾音被当成新问题。检查 `Post-playback cooldown: muting N ms` 是否存在；没有就说明冷却逻辑被绕过。

## 显示与灯效

**OLED 全黑，但日志有 `SH1106 128x64 ready`**
I2C 通了但升压没开。固件已同时发 `0xAD,0x8B`（SH1106/CH1116 的 DC-DC）与 `0x8D,0x14`（SSD1306），若仍黑：确认 VCC 是 3V3、SDA/SCL 没接反、模块是不是 4 针 I2C 版本。

**一通电满屏雪花，按一下 RST 就正常**
面板自己的上电复位还没做完，板级构造函数就把初始化序列发过去了，命令被丢弃，屏停在未初始化的 GDDRAM（雪花）。RST 等于第二次启动，那时面板早已稳定，所以看起来"按一下就修好"。
`port/xiaozhi-companion-s3/companion_s3.cc` 的 `InitializeSh1106Display()` 已内置兜底：进函数先等 350 ms、失败重试 3 次、成功后补发一遍初始化并整屏清黑。若换了更慢的电源仍偶发，把 350 ms 加到 800 ms。

**中文显示成方块**
字库里没有该字（只收了 GB2312），或渲染时字号溢出。用 `python tools/preview_font.py out.png` 生成预览图核对。

**灯带不亮**
九成是数据线接在 `DO` 端。数据必须进 `DIN`；固件侧日志 `LED self-test done` 正常即证明信号已发出。

**待机时看不到灯**
待机是低亮度暖橙呼吸（2→120/6 s），暗环境下才明显。想要更亮改 `motion.c` 的 `MOTION_IDLE` 分支。

## 网络

**`HTTP probe … cannot connect`**
PC 端 `pc_server.py` 没开。云端链路不依赖它，可忽略；`/ping` 只用于开发期连通性自检。

**Wi-Fi 连不上**
日志 `Wi-Fi link lost; retrying` 会一直重试。确认 SSID 是 2.4 GHz（ESP32-S3 不支持 5 GHz）、密码写在本机 `sdkconfig`（不在仓库里）。

**板子 IP 变了**
DHCP 分配。串口日志 `Wi-Fi connected: ip=…` 会打印当前地址；如需固定，在路由器上做 MAC 绑定。

## 构建

**`UnicodeDecodeError: 'gbk' codec can't decode byte 0xbf`**
`sdkconfig` 被写入了 BOM。用 Python 以 `utf-8`（无 BOM）重写。

**`Cannot import module "click"`**
用错了解释器。必须用 `python_env\idf5.2_py3.11_env\Scripts\python.exe`。

**组件下载卡住**
`components-file.espressif.com` 在本网络被 403。本项目已把需要的 `esp_websocket_client` vendored 进仓库，正常情况下不需要联网拉组件。
