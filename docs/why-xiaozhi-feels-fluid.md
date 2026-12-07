# 为什么小智的对话"像真人"——逐层拆解与我们的差距

> 调研对象：`78/xiaozhi-esp32`（v2.6.0，34k star）+ 官方文档站 <https://docs.xiaozhi.me/zh/>。
> 本文件记录 2026-12-07 的源码级对照结论，以及据此在本仓库落地的改动。

## 一句话结论

小智"顺"不是因为它模型更强，而是因为**它从按下唤醒那一刻起，音频就一直在流动**：上行边录边传、服务端边听边识别、下行边生成边播，整条链路只有一次 TLS 握手。我们是"录完→上传→等识别→等 LLM→等整段语音下载完→才播"，每一段都是批处理，四段延迟相加就成了"慢半拍"。

## 一、小智的音频流水线（源码事实）

`main/audio/audio_service.h` 顶部注释把架构写得很直白：

```
(Microphone) -> {Encode Queue} -> [Opus Encoder] -> {Send Queue} -> (Network)
(Network) -> {Decode Queue} -> [Opus Decoder] -> {Playback Queue} -> (Speaker)
```

| 关键常量 | 值 | 位置 | 作用 |
|---|---|---|---|
| `OPUS_FRAME_DURATION_MS` | **60 ms** | `audio_service.h` | 上下行都是 60 ms 一帧，960 个 16 kHz 采样 |
| `MAX_SEND_PACKETS_IN_QUEUE` | 40 帧（2.4 s） | 同上 | 上行抖动缓冲 |
| `MAX_DECODE_PACKETS_IN_QUEUE` | 20 帧（1.2 s） | 同上 | 下行抖动缓冲 |
| `MAX_PLAYBACK_TASKS_IN_QUEUE` | 2 | 同上 | 播放任务限深，天然背压 |

四个独立任务：`audio_input`（读 I2S）、`opus_codec`（编/解码）、`audio_output`（写喇叭），互相用固定深度队列解耦。**任何一段慢都不会把别的段卡死**，只是队列涨落。

## 二、真正的"快"，来自三件事

### 1. 上行是流式的，不是"录完再传"

`application.cc:266` 在录音过程中就把每个 Opus 包发走：

```cpp
if (protocol_ && !protocol_->SendAudio(std::move(packet))) {
```

服务器在用户说话的同时就在跑 VAD/ASR，**用户一停，识别结果几乎立刻可用**——省掉"上传整段 WAV + 服务端从头识别"的那 1–2 秒。

### 2. 下行是流式的，边生成边播

服务端 TTS 每产出一段就把 60 ms 帧推下来；客户端解码队列 → 播放队列 → 立刻出声。**首包到达即可发声**，不必等整段合成完。

### 3. 单连接 + 可打断

- 全程一条 WebSocket（`websocket_protocol.cc`），版本头 `Protocol-Version`，二进制帧走 `BinaryProtocol2/3`；没有"每次请求一次 TLS 握手"。
- `SendAbortSpeaking(reason)` + `ResetDecoder()`：用户插话时**立刻清空播放队列**，从"说"切回"听"，状态机 `kDeviceStateSpeaking → kDeviceStateListening`。

### 4. 会话是连续的

`SetListeningMode(...)` 决定 TTS 结束后回 `idle` 还是继续 `listening`（auto 模式）——这正是"说完就能接着说"的来源。我们的 180 s 会话是同一思路，但没有"边播边听"。

## 三、我们的实现 vs 小智

| 环节 | 小智 | 我们（2026-12-06） | 差额 |
|---|---|---|---|
| 传输 | 常驻 WS，60 ms Opus 帧 | 每轮 3 次 HTTPS POST（ASR/LLM/TTS），每次 TLS ≈150–200 ms | **≈0.5 s** |
| 上行 | 边录边发 | 800 ms 静音判定后整段上传（130–165 KB） | **≈0.9–1.0 s** |
| ASR | 服务端流式，说话中已算完 | 上传完才开始识别 | **≈0.8–1.6 s** |
| LLM | 流式 SSE | 流式 SSE（已做） | 持平 |
| TTS 下发 | 首帧即播 | 整段下载完才开始播（约 5 s 音频 ≈ 0.5–1 s 下载） | **≈0.5–1.0 s** |
| 打断 | 支持（芯片 AEC 参考） | 不支持（无 AEC，边播边听会自激） | 功能缺失 |
| 回声消除 | AFE：AEC + NS + AGC + VADNet | 自研高通 + RMS AGC + 能量 VAD | 远场/外放时差距明显 |

实测我们"说完→出声"约 **3.3–5.1 s**，小智普遍在 **1–2 s**，差额正好落在上表这几段上。

## 四、已落地：流式播放（本轮）

`cloud_tts()` 不再"整段下载完再播"：

1. 先收 **375 ms（6000 采样）** 作预缓冲，用它估峰值、算归一化增益（保留之前"录音棚化"的音量）；
2. 立刻播放，后续每读到一块就换算、写出；
3. 收尾补 120 ms 静音，起头补 100 ms 静音垫（让 I2S DMA 先转起来）。

预期收益：每句回答**提前约 0.5–1.0 s 出声**，且首字不再被 DMA 启动吃掉。

## 五、还没做（按性价比排序）

1. **播放中被打断**：ASRPRO 的唤醒词是硬件识别、不受喇叭干扰，因此**不需要 AEC 也能做"叫名字即打断"**——播放时若收到 `WAKE`，立刻停播、清空 DMA、进入新一轮。成本小、体感提升大。
2. **连接复用**：`esp_http_client` 保持 keep-alive，省掉每轮两次 TLS 握手。
3. **802.1 上行流式**：边录边把 PCM 分片 POST（`Transfer-Encoding: chunked`），服务端边收边识别——需要服务端配合，成本中等。
4. **esp-sr AFE**：从 `espressif/esp-sr` 仓库经 codeload 拉源码当本地组件（CDN 403，但 GitHub 可达），换掉自研 DSP，拿到 AEC/NS/VADNet——这才是"外放也能对话"的根本。

## 六、参考资料

- 音频架构：<https://docs.xiaozhi.me/zh/development/audio-and-aec.html>
- 协议入口：<https://docs.xiaozhi.me/zh/reference/websocket.html>
- 仓库：<https://github.com/78/xiaozhi-esp32>（`main/audio/audio_service.h`、`main/application.cc`、`main/protocols/websocket_protocol.cc`）
