# 云端协议与时延

固件把智能放在云端：ASR、LLM、TTS 三次 HTTPS 调用串成一轮对话。本文记录接口细节、时延预算与失败模式。

## 1. 服务与鉴权

| 项 | 值 |
|---|---|
| Base URL | `https://api.siliconflow.cn/v1`（可在 menuconfig 改） |
| 鉴权 | `Authorization: Bearer <key>` |
| HTTP 客户端 | `esp_http_client` + `esp_crt_bundle_attach`（内置根证书） |
| 超时 | 20 s；TLS 建连约 130–180 ms |

## 2. 三段调用

### 2.1 ASR

```http
POST /audio/transcriptions
Content-Type: multipart/form-data; boundary=----companion7f3a
model=Qwen/Qwen3-ASR-1.7B
file=<16 kHz 单声道 16 bit WAV>
```

响应 `{"text": "..."}`。上传按 16 KB 分块，时长上限 15 s（约 480 KB），日志 `Cloud ASR upload: <ms> ms for <bytes> bytes`。

### 2.2 LLM（流式）

```http
POST /chat/completions
{"model":"deepseek-ai/DeepSeek-V4-Flash","stream":true,"max_tokens":120,
 "temperature":0.7,"enable_thinking":false,
 "messages":[{"role":"system","content":"..."},{"role":"user","content":"..."}]}
```

按 SSE 逐行解析 `data: {...}`，取 `choices[0].delta.content`，`[DONE]` 结束。首 token 时间由 `Cloud LLM first token in <ms> ms` 记录。

系统提示词要求：中文口语、一两句话、**没有联网就不要编造实时信息**（天气/新闻/比分）、没听清就反问。

### 2.3 TTS（流式 PCM）

```http
POST /audio/speech
{"model":"FunAudioLLM/CosyVoice2-0.5B","voice":"FunAudioLLM/CosyVoice2-0.5B:alex",
 "input":"<一句>","response_format":"pcm","sample_rate":16000,"stream":true}
```

响应体是裸 PCM（16 kHz/16 bit/单声道），边收边写 I2S1。首包前有 500 ms 预缓冲（`TTS_PREBUFFER_SAMPLES 8000`），避免 DMA 断粮造成"卡顿"。

## 3. 时延预算（2026-11-24 实测）

| 阶段 | 典型值 | 说明 |
|---|---|---|
| 录音收尾 | 0（说完即停） | VAD 900 ms 静音判定 |
| ASR 上传 | 0.7–1.4 s | 3–5 s 语音、16 KB 分块 |
| ASR 服务端 | 0.5–0.9 s | Qwen3-ASR 比 SenseVoice 快约 5 倍 |
| LLM 首 token | 0.4–2.4 s | 与回答长度/网络有关 |
| TTS 首包 | 0.2–0.3 s | 流式 |
| **合计（说完 → 第一声）** | **3.3–3.5 s** | 最好 3.0 s |

优化手段：LLM 流式 + 按句切分（句子一完成就合成，不等整段）、关闭 thinking、默认短回答（≤25 字）、Wi-Fi 关省电（`WIFI_PS_NONE`）。

## 4. 失败模式

| 现象 | HTTP / 日志 | 处置 |
|---|---|---|
| 余额不足 | `402`，body 含 `insufficient` | 账户充值；免费模型也要求账户有可用余额 |
| Key 无效/跨地域 | `401 Incorrect API key provided` | 检查 key 与 base URL 是否同一地域 |
| TLS 内存不足 | `mbedtls_ssl_setup returned -0x7F00` | 确保同一时刻只有一条 TLS；降低 TCP/SSL buffer |
| 模型下架 | `400 Model does not exist` / `403 Model disabled` | 换模型（见 `main/Kconfig.projbuild` 默认值） |
| 网络抖动 | `cannot connect` | 固件重试一次；Wi-Fi 断线自动重连 |

## 5. 成本

单轮约 **¥0.005**，构成大致是：TTS 按 UTF-8 字节计费占大头，ASR 与 LLM 为低价/免费档。控制成本的三个开关：唤醒才开麦（不常听）、回答限长、录音上限。

## 6. 为什么不用 WebSocket

小智（xiaozhi-esp32）用常驻 WebSocket + Opus 流做端到端流式，适合"边说边传、可打断"。本项目当前是"说完再传"的 HTTP 三段式，实现简单、可观测性好；WebSocket 通路代码保留在 `COMPANION_PIPELINE_STREAM` 编译档，等需要 barge-in 时再启用。
