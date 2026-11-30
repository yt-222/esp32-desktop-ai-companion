# ESP32 Desktop Voice Companion（旧版 README · 历史存档）

> ⚠️ 这是 2026-11-30 之前的 README，内容是按日期累积的状态流水账，保留作历史记录。
> 最新介绍见 [../../README.md](../../README.md)，当前状态见 [../../PROJECT_MEMORY.md](../../PROJECT_MEMORY.md)。

> New here? Read [`PROJECT_MEMORY.md`](../../PROJECT_MEMORY.md) first - it is the
> single-file project memory (status, wiring, decisions, next steps).
> Latest status (2026-11-30): repo is public under MIT; OLED font bitmaps were
> regenerated from OFL fonts (Noto Sans SC + Cascadia Mono); secrets were scrubbed
> and a pre-commit scanner was added. Running firmware is the 2026-11-29 build;
> the font build (0x149460) is compiled but not flashed yet. Details: PROJECT_MEMORY.md.

项目完整背景、硬件清单、已验证进度和后续开发顺序请先阅读
[`PROJECT_CONTEXT.md`](PROJECT_CONTEXT.md)。
独立交接时间线、验证矩阵和分优先级恢复步骤见 [`HANDOFF.md`](HANDOFF.md)。

The current ESP-IDF firmware combines ASRPRO UART `WAKE` detection, INMP441
capture with 1.5-second silence termination and a 15-second hard limit,
24-bit-to-16-bit mono PCM conversion, and a length-framed WAV stream over the
ESP32-S3 native USB Serial/JTAG console. Wake-to-WAV is verified. VAD is
implemented, but silence termination is not accepted yet: device logs stopped
at 1.78 seconds while the matching WAV still contains blocks above the silence
threshold. The 15-second limit also awaits hardware verification.
The latest VAD diagnostic confirmed that online VAD energy and PSRAM readback
match, while the host-parsed WAV block energy still differs. The active source
now forces LF line endings on the USB Serial/JTAG stdout path before sending
binary WAV data (`vfs` dependency); this is a suspected transport fix, not yet
confirmed by a controlled post-fix WAV. The `0x410d0`-byte image was built and
flashed to COM25 with hash verification. A subsequent approximately 300-second
listener window received no new `WAKE`, VAD log, or WAV payload. The user
reported calling the wake phrase and that the listener-ready prompt was not
clearly delivered in the conversation. That window is an invalid/idle sample,
not firmware pass or failure. The listener is stopped. See `HANDOFF.md` for the
full chronology and the explicit short-listener recovery procedure; keep
`PROJECT_CONTEXT.md` updated after each test or code change.

Status as of 2026-11-13 (offline check only, no listener, no reset, no flash):
the four source files in this workspace and in `F:\espidf\companion-build-src`
have identical SHA-256 hashes, and the built image is still the `0x410D0`-byte
LF-fix build (2026-11-10 19:09:55) whose ELF contains
`esp_vfs_dev_usb_serial_jtag_set_tx_line_endings`. In ESP-IDF 5.2.3 the console
stdout path reaches `usb_serial_jtag_write()` (`components/vfs/vfs_console.c:212-214`),
and that function only inserts `\r` when `s_ctx.tx_mode != ESP_LINE_ENDINGS_LF`
(`components/vfs/vfs_usb_serial_jtag.c:155-160`), so the fix is correctly wired
but still unproven at runtime. All historical `inmp441*.wav` files are gone from
`%TEMP%`, so the earlier energy-mismatch findings cannot be re-analysed and a new
controlled capture is required. No ESP32-S3 serial port is currently enumerated
(only Bluetooth COM6/7/10/12; COM25 is absent), so hardware verification cannot
run until the board is plugged in. See `PROJECT_CONTEXT.md` section 16.

Status as of 2026-11-22 (first live capture, no flash): the board enumerates as
`COM25` (ESP32-S3 USB-Serial-JTAG, `VID_303A&PID_1001`). The running image is the
workspace build artifact - boot log `ELF file SHA256: 5183d4d23...` equals the app
descriptor in `build\companion_uart_probe.bin`, and `objdump` shows
`movi.n a10, 2` + `call8 esp_vfs_dev_usb_serial_jtag_set_tx_line_endings` inside
`app_main`, so the LF fix is in the flashed firmware. One wake-to-WAV round trip
captured `capture.wav` = 83,244 bytes exactly, header self-consistent
(`riff_size+8 = 83236`, `data_size = 83200`), PCM `0x0D` count (252) below
`0x0A` count (322), and host block 129 energy 6,442,860 identical to the device
log - **LF-fix WAV integrity verified on one sample**. VAD silence termination was
observed twice (41,600 and 28,480 frames) with host-side tail energy (6,442,860
and 9,590) agreeing with the device, so the old "tail still above threshold"
anomaly does not reproduce. The 15-second hard cap was then verified on the fourth
attempt (continuous loud counting): `Maximum recording duration reached`,
`frames=240000, PCM bytes=480000`, `WAV_BEGIN:480044` received byte-exact, header
self-consistent, `0x0D=1970 < 0x0A=2537`, and host block 749 energy 62,074,145 equal
to the device log - so a single 480 KB USB packet also survives intact. Opening the
port resets the chip (`rst:0x15 USB_UART_CHIP_RESET`), which is expected. Three
follow-up issues were then actioned in source on the same date (see the next
paragraph). See `PROJECT_CONTEXT.md` section 17.

Status as of 2026-11-22 (gain + flash config; **built but not flashed**): a x4
(+12 dB) saturating PCM gain (`MIC_PCM_GAIN`, applied in `apply_pcm_gain()` before
the samples reach the PSRAM buffer or the VAD energy accumulator) was added, and
`sdkconfig` was changed from `CONFIG_ESPTOOLPY_FLASHSIZE="2MB"` to `"16MB"` in
both the workspace and `F:\espidf\companion-build-src`. The VAD logic itself is
unchanged (RMS 200, 3 start blocks, 75 silence blocks, 240,000-frame cap), so the
x4 gain effectively lowers the start threshold to RMS 50 of the raw signal, which
addresses the RMS 197-199 false-silence dips, and lifts the -20 dBFS capture level
toward -8 dBFS without clipping the known 3,410 peak. The build succeeded:
`companion_uart_probe.bin` = 266,592 bytes (`0x41160`, SHA-256 `22236F59...`),
`nm` shows `apply_pcm_gain`, and `objdump` shows `slli a2, a2, 2` plus the
`0x7fff`/`0xffff8000` clamps, so the gain and the `clipped_samples` counter are
compiled in. esptool now emits `--flash_size 16MB`. The board still runs the
previous `0x410D0` image; the new firmware has **not** been flashed and its
runtime behaviour (clip count, level, VAD timing) is **unverified**. See
`PROJECT_CONTEXT.md` section 18.

Status as of 2026-11-22 (gain build **flashed and verified**): `idf.py -p COM25
flash` wrote 266,592 bytes to `0x10000` with a verified hash, and the new boot log
reports `SPI Flash Size : 16MB` (the 2048k mismatch warning is gone),
`Compile time: Nov 22 2026 15:13:55` and `ELF file SHA256: 56241a16a...`, so the
new image is really running. A 240 s listener window with the new
`--exit-after-wav 1` option captured `capture-1.wav` = 172,204 bytes exactly
(`riff_size+8` and `data_size+44` both 172,204), 86,080 frames = 5.38 s, stopped
by `silence=75`, with `PCM gain=4x clipped_samples=0` and host tail block 268
energy 171,536 equal to the device `Final stored PCM block energy=171536`. Level
improved as designed: peak 3,410 -> 9,184 (-19.7 -> -11.0 dBFS), whole-file RMS
307 -> 1,102 (-40.6 -> -29.5 dBFS), noise floor -62 dBFS, zero clipping. However,
normal speech still sits near -40 dBFS per second while the prompt tone already
peaks at 9,184, so a larger fixed gain would clip - the remaining gap needs
dynamic gain (AGC) rather than another constant factor. Note that with a x4 gain
every sample is a multiple of 4, so `0x0A`/`0x0D` can no longer occur in the low
byte and the old "cr < lf" CRLF check loses its power for this build; integrity
now rests on byte-exact length plus the device/host block-energy equality. See
`PROJECT_CONTEXT.md` section 19.

Status as of 2026-11-22 (software AGC + hysteresis VAD; **built but not flashed**):
the x4 fixed gain was replaced by a peak-envelope AGC in `main/main.c`
(target peak 12,000, gain clamped to 1x-16x, unity gain while the chunk peak is
below 200 so silence is not amplified), and the VAD now accumulates energy from
the raw pre-AGC samples with hysteresis (start RMS 200, keep RMS 100). Build
succeeds: `companion_uart_probe.bin` = 266,864 bytes (0x41270), SHA-256
`B2DECAEE...76FA16`, with `clamp_int16` in the symbol table and `apply_pcm_gain`
gone; partition use 75% free. The image has **not** been flashed, so clipping,
level (~ -18 dBFS target), VAD timing and the new `PCM AGC gain_q8 min=/max=`
log are all **unverified**. Build recipe: use the IDF venv python
(`G:\Users\lzz\.espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe tools\idf.py build`) because
`tools\idf-python\3.11.2\python.exe` lacks `click`. See `PROJECT_CONTEXT.md`
section 20.

Status as of 2026-11-22 (AGC build **flashed and verified**): the 266,864-byte AGC
image was flashed to `COM25` (hash verified) and the boot log reports
`Compile time: Nov 22 2026 15:32:07` and `ELF file SHA256: d7952c8bc...`. A 900 s
listener window with `--exit-after-wav 1` captured
`_work\captures\20261122-154033-agc-retest-long\capture-1.wav`: 176,684 bytes
exactly (`riff_size+8` and `data_size+44` both 176,684), 88,320 frames = 5.52 s,
stopped by `silence=75`, `PCM AGC gain_q8 min=256 max=4096 clipped_samples=0`,
host tail block 275 energy 20,777 equal to the device's `Final stored PCM block
energy=20777`. Level rose from -29.5 to -23.8 dBFS whole-file RMS (peak -11.0 ->
-8.7 dBFS, still zero clipping) and the speech seconds from -42..-40 to
-35..-29 dBFS, i.e. about +6 dB over the fixed x4 gain, but still roughly 10 dB
short of the -20..-12 dBFS ASR range because peak-envelope AGC lags and speech
crest factor is 13-18 dB. The VAD hysteresis works as designed (blocks at raw
RMS 66-162 correctly reset the silence counter), yet speech start still depends
on a few blocks above RMS 200. An earlier 240 s window captured nothing because
the "listener ready" message only reached the user as that window closed - recorded
as no valid sample, not a firmware fault. Next step: esp-sr AFE (NS + AGC +
VADNet). See `PROJECT_CONTEXT.md` section 21.

Status as of 2026-11-22 (self-built DSP front end; **both builds flashed and
verified**): `espressif/esp-sr` could not be fetched on this network - the
component CDN answers 403 AccessDenied after redirecting to
`components-file.espressif.com.cn`, GitHub resets the connection, the usual
mirrors time out and no local proxy listens - so the front end is now hand-written
in `main/main.c`: one-pole ~30 Hz high-pass, per-16 ms-chunk RMS AGC with a
-19.9 dBFS target, RMS gate at 60, gain smoothing plus per-sample interpolation,
a soft knee at 26000, and a VAD that runs on pre-gain samples (start 100, keep 70).
The first image (267,136 bytes, `ELF file SHA256: e69fc6a14...`) captured
`_work\captures\20261122-170130-dsp-retest\capture-1.wav` (162,604 bytes exactly,
81,280 frames = 5.08 s, `silence=75`, `gain_q8 min=256 max=6111 limited=0
hard_clipped=0`, host tail block 253 energy 844,149 equal to the device value),
with speech seconds at -29.5..-24.1 dBFS - but its gain was already clamped at the
24x ceiling and most speech blocks measured raw RMS 87-131, below the then 150
start threshold, so quiet speech could fail to trigger. The second image
(267,120 bytes, `ELF file SHA256: 94f36eac9...`, confirmed by reading the same SHA
out of the binary's app descriptor at offset `0xB0`) raises the ceiling to 64x,
gates on chunk RMS 60 and lowers the VAD to start 100 / keep 70; its capture
`_work\captures\20261122-171417-dsp2-retest\capture-1.wav` is 350,124 bytes
exactly, 175,040 frames = 10.94 s, ended by `silence=75`, `gain_q8 min=256
max=11162 limited=0 hard_clipped=0`, with speech seconds at -28.4..-21.5 dBFS,
peak -6.3 dBFS, and the final silent second at -57.2 dBFS - the 64x gain is not
applied to the noise floor, and the block-level AGC target is met (43.6x on quiet
chunks). No NS or AEC yet. See `PROJECT_CONTEXT.md` section 22.

Status as of 2026-11-22 (MAX98357A playback path **verified**): the amplifier now
has its own controller (I2S1) on `BCLK=GPIO15`, `LRCK=GPIO16`, `DOUT=GPIO17`,
because the microphone owns I2S0. A boot-time self-test plays 1 kHz/600 ms, then
1.5 kHz/300 ms, then 800 Hz/300 ms at -12 dBFS through a 1024-point sine table
with 8 ms ramps; mono samples are duplicated into both I2S slots. The 272,800-byte
image (`ELF file SHA256: 50081b4b7...`) logged the three tones at 1602/1902/2202 ms,
i.e. each blocking `i2s_channel_write()` took exactly its audio duration - the
DMA really is consuming 16 kHz frames - and the user confirmed hearing all three
tones. See `PROJECT_CONTEXT.md` section 23.

The Arduino UART probe has been verified on hardware. The ESP-IDF UART firmware
was also built from the English-path copy at
`F:\espidf\companion-build-src`, flashed to the ESP32-S3 on `COM25`, and
confirmed to start at 115200 baud. Three wake-acceptance messages were captured
in total on 2026-11-07; the logs do not prove that they were three consecutive
calls. The UART receive path is verified, while consecutive-call acceptance is
not. The INMP441 standalone diagnostic passed a controlled quiet-versus-speech
response comparison. The integrated test captured UART bytes `57 41 4b 45`,
accepted the wake event, recorded 80,000 frames, and saved a valid five-second
WAV at 16 kHz, mono, 16-bit. Two VAD runs ended at 28,480 frames, but offline
analysis of both WAVs found sustained 20 ms blocks above the configured silence
threshold near their ends. This conflicts with the firmware stop logs, so
silence termination is not verified and neither run validates the 15-second
ceiling. Full evidence and WAV paths are recorded in `PROJECT_CONTEXT.md`.

## Recommended INMP441 wiring

The verified UART build reserves GPIO43 and GPIO44 for the ASRPRO link. The
standalone I2S diagnostic uses these currently unassigned pins:

```text
INMP441 SCK -> ESP32-S3 GPIO4
INMP441 WS  -> ESP32-S3 GPIO5
INMP441 SD  -> ESP32-S3 GPIO6
INMP441 L/R -> GND             (left channel)
INMP441 VDD -> ESP32-S3 3V3   (do not use 5V)
INMP441 GND -> ESP32-S3 GND
```

The user reports that this wiring is connected. GPIO0, GPIO19/20, GPIO43/44, GPIO45/46, and the board's
RGB-related GPIO are intentionally left unused for this test.

The supplied schematic and pinout image refer to the same physical board even
though their titles differ. The INMP441 datasheet specifies 1.62-3.63 V power
and 24-bit standard-I2S output. The recording firmware will therefore receive
the microphone in a 32-bit I2S slot and convert the valid 24-bit samples to
16-bit mono PCM for the WAV file. With L/R connected to GND, the microphone is
read from the left channel. The supplied module photos show a six-pin board
with only `L/R`, `WS`, `SCK`, `SD`, `VDD`, and `GND`; `CHIPEN` is not exposed and
is handled by the module circuitry.

`main/main.c` is the integrated UART + I2S + WAV capture firmware. It waits for
`WAKE` on UART1 (GPIO44 RX / GPIO43 TX), records up to 15 seconds from INMP441
at 16 kHz, stops after 1.5 seconds of detected silence, converts the samples to
mono 16-bit PCM, and writes a WAV frame to the native USB Serial/JTAG console.
The 15-second buffer is allocated from Octal PSRAM. The standalone diagnostic produced a quiet
baseline (`RMS=13064.1`) and a controlled speech sample (`RMS=107890.9`), about
8.3x higher. The integrated wake-to-WAV path has also passed: the captured WAV
contains 80,000 frames and 160,000 bytes of PCM audio. See `PROJECT_CONTEXT.md`
for the full validation record.

## UART wiring

- ASRPRO PA2 / UART TX -> ESP32-S3 GPIO44 / UART1_RX through the level shifter
- ESP32-S3 GPIO43 / UART1_TX -> ASRPRO PA3 / UART RX through the level shifter
- ASRPRO GND <-> ESP32-S3 GND
- UART format: 115200 baud, 8 data bits, no parity, 1 stop bit
- USB Serial/JTAG console: ESP32-S3 native USB port (reported as COM25 on this setup)

The ASRPRO wake callback transmits `WAKE` when `snid == 0`. The ESP32 accepts
the token with or without a line ending and prints raw UART bytes and a
wake-event message to its USB Serial/JTAG console. The UART link was verified
previously with three cumulative wake-acceptance logs. The integrated test has
now also captured `57 41 4b 45`, accepted the event, and completed WAV transfer.

## Build and flash

Use an ESP-IDF 5.2.x PowerShell environment. Because the original Chinese path
can trigger toolchain path-encoding failures on this setup, build and flash from
the English-path copy:

```powershell
cd F:\espidf\companion-build-src
idf.py set-target esp32s3
idf.py build
idf.py -p COM25 flash monitor
```

Verified on 2026-11-04: `companion_uart_probe.bin` was built successfully,
flashed and hash-checked on `COM25`, and the firmware printed:

```text
ASRPRO UART1 ready: RX=GPIO44 TX=GPIO43 baud=115200
```

## Status as of 2026-11-22 (host PCM playback path)

Verified today, with captured logs and files under `_work\captures\`:

- **LF line-ending fix**: byte-exact WAV transfer over USB Serial/JTAG, confirmed
  on five captures (length, RIFF/data sizes, and the last 20 ms block energy all
  match the device log).
- **VAD silence stop** (1.5 s) and the **15 s recording cap**: both triggered and
  completed with `HEADER_CONSISTENT=1` WAVs.
- **DSP front end** (4th-order-ish high-pass, RMS-target AGC up to 64x, soft
  limiter, hysteresis VAD at start=100 / keep=70): speech blocks now sit around
  -24 dBFS with `limited=0 hard_clipped=0`.
- **MAX98357A playback** on I2S1 (BCLK=GPIO15, LRCK=GPIO16, DOUT=GPIO17, SD tied
  to 3V3): boot self-test tones were heard by the user, and the blocking I2S
  write timestamps prove the DMA really consumes at 16 kHz.
- **Host PCM playback**: firmware accepts `PCM_BEGIN:<n>\n` + raw 16 kHz mono
  16-bit PCM on stdin and answers `PCM_PLAYED:<n>`. A Chinese TTS sample
  (275,200 B, 8.60 s) transferred in 8.60 s wall-clock with `PLAY_OK`.

Not yet verified: whether that TTS sentence is actually intelligible on the
speaker, comfortable listening volume, Wi-Fi connectivity, and any
ASR/LLM/TTS networking. The `esp-sr` component download is blocked on this
network (CDN returns 403, GitHub is reset), so the current DSP chain is
hand-written and dependency-free.

### Host PCM integrity (fixed 2026-11-22)

Pushing PCM to the speaker used to add a faint crackle: `CONFIG_NEWLIB_STDIN_LINE_ENDING_CR`
made the USB Serial/JTAG VFS rewrite every incoming `0x0D` byte into `0x0A`
(`vfs_usb_serial_jtag.c:197-199`), corrupting roughly 1 in 16 audio samples.
The TX direction had been fixed back on 2026-11-10, but the RX direction had
never carried binary data before.

Fix: `esp_vfs_dev_usb_serial_jtag_set_rx_line_endings(ESP_LINE_ENDINGS_LF)`.
The transfer protocol now carries a checksum (`PCM_BEGIN:<bytes>:<crc>`) and the
firmware buffers the whole clip in PSRAM before playing, so a corrupted or
truncated upload is rejected instead of being played as noise. Verified with
275,200 B and 812,800 B payloads at up to 160 kB/s: device and PC checksums match
and `PLAY_OK` is returned.

The steady hiss/hum heard while audio played turned out to be an amp power
problem, not a data problem (PROJECT_CONTEXT.md section 26): digital silence and
1 kHz tones were clean, a 5 kHz low-pass changed nothing, and the noise shrank
monotonically with playback level (-2.7 / -10.7 / -18.7 dBFS). Moving the
MAX98357A VIN from the board 5V rail to a separate 5V supply (common ground)
made the same clip sound "much better" per the user.
Final hardware rule: dedicated 5V (>=1 A) for the amp plus 470 uF + 0.1 uF
across VIN/GND, and keep network-TTS downlink peaks near -12 dBFS.

### Wi-Fi and LAN server link (verified 2026-11-22)

The firmware now joins the 2.4 GHz AP at boot (`wifi_start_sta()`) and probes the
companion PC server with `GET /ping` (`http_probe()`), both configured through
`main/Kconfig.projbuild` (SSID/password/host/port) so no credentials live in the
logic. Boot log on a verified run:

```
I (1222) companion: Wi-Fi STA started, connecting to "<ssid>"
I (4877) wifi:connected with <ssid>, aid = 2, channel 6, 40D, bssid = <ap-bssid>
I (5885) companion: Wi-Fi connected: ip=<ESP32_LAN_IP>
I (5885) companion: Wi-Fi AP: ssid="<ssid>" rssi=-44 dBm channel=6
I (5915) companion: HTTP probe http://<PC_LAN_IP>:8000/ping -> status=200 length=96
```

Two supporting changes: the app partition moved to a custom `partitions.csv`
(3 MB factory, 70% free) because Wi-Fi/HTTP pushed the image to 941 KB, and
`CONFIG_FREERTOS_HZ` went from 100 to 1000 after a real bug: `pdMS_TO_TICKS(5)`
rounds to 0 at 100 Hz, so the stdin playback task busy-waited at priority 5,
starved IDLE0, and prevented `app_main` from ever reaching Wi-Fi init (watchdog
traces every 5 s, no Wi-Fi logs). The idle branch now always yields at least one
tick.

Not yet verified: audio transfer over HTTP, ASR/LLM/TTS round trip, and
reconnections after AP restarts.

## Audio upload to the PC server (verified 2026-11-22)

The firmware now pushes each finished recording to the LAN server right after
streaming it over USB serial. `upload_recording()` POSTs the same 44-byte WAV
header plus 16 kHz/16-bit mono PCM to `http://<PC_LAN_IP>:8000/upload` in 2 KB
chunks (firmware 942,512 B, 70% partition headroom). The serial WAV path is
unchanged, and an offline Wi-Fi link only logs a warning.

The PC side (`_work/tools/pc_server.py`, "CompanionPC/0.2") validates the RIFF
header and length, writes `_work/captures/uploads/upload-<timestamp>.wav`, and
answers with byte count, frame count, duration and format.

One live run, all evidence consistent:

- `ASR wake event accepted` -> 3.40 s capture, `silence=75` at block 170,
  `Capture complete: frames=54400, PCM bytes=108800`.
- Serial capture `108,844 B`, `HEADER_CONSISTENT=1`, tail block energy
  628,190 equal on both sides.
- Device log `Recording uploaded: 108844 bytes -> status=200`, PC log
  `upload 108844 bytes (54400 frames) ... in 310 ms`, `POST /upload 200`.
- The serial copy and the uploaded copy are byte-identical
  (SHA-256 `823EA4E9...D674B398`), audio RMS -26.3 dBFS, peak -11.1 dBFS,
  clipped 0.

Fixed on the way: `wifi_is_connected()` was defined above the
`WIFI_CONNECTED_BIT` macro, so the first build failed with
`'WIFI_CONNECTED_BIT' undeclared`; it now tests `BIT0` directly.

Next: speech-to-text on the PC, then LLM reply, then TTS playback over the
already-verified PCM path.

## Streaming link (xiaozhi-style WebSocket) - built 2026-11-22, NOT yet flashed

Replaced the "wait for the whole utterance, then POST a WAV" path with a
streaming one, following `78/xiaozhi-esp32` (its protocol doc and audio
architecture are mirrored in `_work/refs/xiaozhi/`):

```text
robot  -> hello                       {format:pcm, 16000 Hz, mono, 16 bit, 20 ms}
robot  -> listen start                wake word accepted
robot  -> binary 640 B frames         every 20 ms, while the user speaks
robot  -> listen stop                 VAD closed the utterance
server -> stt / llm / tts start-stop  JSON events
server -> binary 640 B frames         played as they arrive
```

- Firmware: new `ws_*` helpers in `main/main.c` (`esp_websocket_client` 1.8.0
  vendored into `components/`), `COMPANION_WS_HOST/PORT` in
  `main/Kconfig.projbuild`. With the socket up, the device streams chunks
  instead of dumping WAV over serial and uploading; offline it falls back to
  the old, verified path.
- Binary: `companion_uart_probe.bin` = 963,232 B (`0xEB2A0`), SHA-256
  `65ABAEF4...0E92D30A`, 69% of the app partition free.
- PC: `_work/tools/ws_server.py` (Whisper -> LLM -> per-sentence SAPI TTS,
  streams audio as each sentence is ready, barge-in on a new `listen start`).
- Verified without hardware: `_work/tools/ws_client_test.py` streams a known
  TTS file and receives a 6.46 s reply (`_work/captures/ws-reply.wav`); ASR
  returned the exact sentence, LLM fell back to the canned line (no key yet).
- Not verified: the device half (not flashed yet) - the board still runs the
  HTTP-upload build. Residual latency is dominated by Whisper on CPU
  (~4.6 s for 8.6 s of audio with `small` int8).


## Cloud-direct pipeline (built 2026-11-22, NOT flashed)

The PC is out of the audio path: the board talks to cloud APIs by itself.

- `record` -> `POST <base>/audio/transcriptions` (multipart WAV, streamed in
  4 KB chunks) -> `POST <base>/chat/completions` (JSON) ->
  `POST <base>/audio/speech` (`response_format=pcm`, `sample_rate=16000`,
  `stream=true`) -> PCM written straight into I2S1 while it arrives.
- Defaults: base `https://api.siliconflow.cn/v1`, ASR
  `FunAudioLLM/SenseVoiceSmall`, TTS `FunAudioLLM/CosyVoice2-0.5B`
  (voice `...:alex`), LLM `Qwen/Qwen3-8B`; LLM base/key fall back to the
  voice ones when left empty.
- `main/Kconfig.projbuild` now has a three-way `COMPANION_PIPELINE` choice:
  `CLOUD` (default), `STREAM` (the PC WebSocket server), `SERIAL` (the
  original serial WAV dump). The WebSocket code is compiled out of the
  CLOUD build.
- Binary: 1,042,192 B (`0xFE710`), SHA-256 `19476C78...92144920`, 67% of
  the app partition free. Only three `-Wunused-function` warnings
  (`write_wav_stream`, `upload_recording`, `wifi_is_connected`), kept for
  the STREAM/SERIAL paths.
- Not verified: any cloud round trip. `COMPANION_CLOUD_API_KEY` is empty and
  the image is not flashed; the board still runs the HTTP-upload build
  (`0xE61B0`). Needs a SiliconFlow key (free tier requires real-name
  verification), then a host-side curl of the exact same requests before
  flashing.
### First on-device cloud attempt (2026-11-22 21:21) - blocked by 402

Flashed and listened. The turn ran end to end up to the HTTP layer:

- wake at 194.7 s, capture 62,720 frames (3.92 s), `silence=75`, gain max
  10,859, no clipping;
- `esp-x509-crt-bundle: Certificate validated` (TLS chain OK on device);
- `Cloud ASR: status=402 bytes=82` - `Sorry, your account balance is
  insufficient`. A PC re-probe with the same key returned 402 too, so this is
  account quota, not firmware.

Still unverified on hardware: `Cloud heard/says/TTS played` (never reached) and
any sound from the speaker. Next step is account-side (real-name verification
or a small top-up), then the same listen-one-turn procedure.
### Cloud pipeline verified end to end (2026-11-22 21:33)

After the account was topped up, one complete turn ran entirely on the board
(no PC): wake 53.78 s -> 4.70 s of speech -> ASR 2,155 ms
("网络今天天气有点冷，我该穿什么呢？") -> LLM 1,532 ms
("今天天气挺冷的，建议你穿厚点，比如加绒外套或者毛衣，别光着膀子。") ->
TTS streamed and played (`Cloud TTS played: 95319 samples (5.96 s)`).

- End to end: 4.1 s from end of speech to first sound; 9.8 s from wake.
- Known issues: SenseVoice inserts a spurious "网络" at the head of the
  sentence; 4.1 s first-sound latency can be cut by reusing the three TLS
  connections and streaming TTS per sentence.
- Still needs a human ear: serial logs prove PCM was written to I2S1 and
  drained, but only the user can confirm the speaker actually made sound.
### Adaptive VAD for quiet / distant speech (2026-11-22, built, NOT yet flashed)

The user reported "sometimes it does not answer, and I have to talk right into
the mic". Measured VAD block energies from the last three turns show why: the
start threshold was a fixed RMS 100 (energy 3,200,000), while speech blocks
measured RMS 42-70 (0.55M-1.5M) - almost every speech block sat *below* the
threshold, so a turn only started when a plosive happened to spike.

- `main/main.c` now derives both thresholds from a slow noise-floor estimate:
  start = clamp(noise x 2.2, 40, 100), keep = clamp(noise x 1.2, 24, start).
  Only pre-speech blocks below the current start threshold train the floor, so
  a loud sentence cannot mask the next one.
- VAD logging gained `noise=`, `start_rms=`, `keep_rms=`.
- A turn with no speech for 3 s is aborted (instead of uploading 15 s of room
  noise) and plays a two-beep hint, so "it said nothing" becomes audible.
- Build: `0xFF7A0` = 1,047,456 B, `main/main.c` SHA-256 `2D75BB5B6FC6C9C1...`,
  67% partition free. Not flashed yet - the board still runs the 0xFF390 build.
- Diagnostic split: if the log shows no `ASR wake event accepted` line at all,
  the miss is the ASRPRO wake word, not this firmware's VAD or the cloud call.
### Always-listen mode + honest LLM (2026-11-22, built, NOT yet flashed)

The user reported (m02544): "at a distance it does not hear me, and some answers
were off-topic."

- **Root cause of "no reaction at a distance"**: the wake word is recognised by
  the ASRPRO board with its own microphone. When that misses, this firmware sees
  no `WAKE` bytes at all and nothing downstream runs. So the fix cannot live in
  the VAD - the wake word has to become optional.
- `CONFIG_COMPANION_ALWAYS_LISTEN` (default y) keeps I2S0 open in `app_main()`
  and starts a turn by itself whenever speech rises above the adaptive floor;
  no wake word, no UART round trip. A 500 ms gap after each turn lets the
  speaker's echo die before the next capture, and the no-speech window is 10 s
  (below the 15 s cap) so an empty room never becomes an upload.
- The double beep for "heard the wake word, heard no sentence" is suppressed in
  this mode, because it would be mistaken for an answer.
- LLM switched to `deepseek-ai/DeepSeek-V4-Flash` (831-1,170 ms, most natural
  answers in a four-model comparison) and the system prompt now forbids
  inventing real-time facts: "you are offline, say so instead of making up
  weather/news/scores", plus "ask back instead of guessing" when the transcript
  looks incomplete.
- Build: `0xFF030` = 1,044,528 B, SHA-256 `EFB87EA1...`, 67% partition free.
  Verified inside the image: the new prompt text, the always-listen banner and
  the two model names.
- Verified: compiles, image contents. **Not verified: no flash yet** - the board
  still runs the 21:47 build. To confirm after flashing: does a normal-volume
  sentence at 1.5-2 m start a turn (`start_rms` should read 40-60), does an
  empty room stay quiet, and does the answer stop inventing the weather.

## Status as of 2026-11-22 22:12 (self-talk fixed, far-field next)

- Self-talk fixed and verified: the I2S startup transient was being classified as
  speech on block 4 (80 ms, energy 600k-880k) and a steady ~520k room hum sat
  above the keep threshold, so every turn ran the full 15 s and the cloud ASR
  only ever got "嗯。". The high-pass moved from ~30 Hz to ~140 Hz, a 200 ms
  settle window now precedes any speech decision, the noise floor learns from
  all pre-speech blocks (not just sub-threshold ones), and a turn needs at least
  6 voiced blocks (120 ms). A 50 s idle run afterwards: `turns=0`, `noise=10-12`.
- Still failing at distance: at 1.5-2 m a normal voice arrives at RMS 25-32 while
  the start threshold was RMS 55, so turns were only triggered by transients or
  by leaning in. Cause is twofold: thresholds too high for this capsule, and the
  noise floor was seeded from the very transient that should be ignored.
- Built but **NOT flashed**: `0xFF0F0` = 1,044,720 B, SHA-256 `B35D4A8B...`
  (floor seeded after the settle window, start RMS 22, keep RMS 14, AGC gate 18
  and ceiling 160x so distant speech is actually loud by the time it reaches the
  cloud ASR). Next session: flash it, confirm 60 s of empty room stays silent,
  then confirm a 1.5-2 m sentence transcribes correctly.
- The board currently runs `0xFF0E0` (SHA-256 `2F870EF0...`), which is the
  self-talk fix without the far-field tuning.

## Status as of 2026-11-24 16:35 (far-field pickup works, needs an address filter)

- `0xFF0F0` flashed. Far-field pickup **verified**: three turns in an idle window were
  triggered by real speech 1.5-2 m away and transcribed correctly ("什么东西？你说为什么
  要十块钱？你也是花钱了吗？" -> "哈哈，我是免费的小诺，不要钱！"). The threshold now
  follows the floor (`noise=15 -> start_rms=33`, `noise=6 -> start_rms=22`) instead of the
  fixed RMS 55 that distant speech could never cross.
- New problem, by design of always-listen: it answers **any** conversation in the room
  (it replied to two unrelated exchanges in the same log). Next change: address filter -
  only continue when the transcript mentions "小诺"; otherwise log
  `Ignored: not addressed` and stay silent. Alternatives: gate on the ASRPRO `WAKE` token
  again, or wait 1.5 s for the speaker to finish.
- Tool fix: `_work\tools\cloud_log.py` now ignores turn markers until this boot's own
  banner appears; stale USB-CDC output used to make it exit 0.2 s after opening the port.

## Status as of 2026-11-24 17:15 (always-listen conversation gating)

Verified on hardware (serial logs kept under `_work\captures\`):

- **Playback no longer stutters.** Root cause was not DMA starvation but
  `mbedtls_ssl_setup` returning `-0x7F00` (`MBEDTLS_ERR_SSL_ALLOC_FAILED`): the
  streaming LLM TLS session stayed open while every TTS sentence opened another.
  Sentences are now queued (`STREAM_QUEUE_MAX 4`) and synthesised one at a time
  after the LLM stream closes, and the TCP/TLS buffer sizes were pulled back to
  16 KB / 4 KB. Log now shows `TTS open: free heap …, largest internal …`
  followed by a complete `Cloud TTS played` line.
- **No more self-triggering.** After our reply finishes, recording stays muted
  for 1.2 s (`Post-playback cooldown: muting 696 ms`), so the speaker tail is no
  longer transcribed as a new question.
- **Only addressed speech is answered.** `turn_is_addressed()` requires a name
  (`小诺 / 小罗 / 小鹿 / 小洛 / 小娜 / 诺同学 / 同学`) within the first ~12
  characters, otherwise the turn is dropped as `Ignored: not addressed` with no
  LLM/TTS call. A follow-up within 25 s of the end of our reply is accepted
  without repeating the name.
  - The name list was widened after the ASR wrote "小罗同学" and the turn was
    wrongly dropped (user reported "说话没反应").

Fixed but not yet re-measured:

- Sentence splitting now stops only on UTF-8 character boundaries
  (`utf8_complete_prefix()`), so the TTS request can no longer carry half a
  Chinese character (`梦\xef\xbc\x9f` was observed in the 17:12 log).
- Current image: `0xFF6C0` = 1,046,208 B, SHA-256
  `459FCFF79D85D3D44C501FEC3F2423F138857DD39D59272416CC916E70566887`,
  67% free in the 3 MB app partition.

Still missing: AEC (self-hearing is avoided only by the 1.2 s cooldown),
streaming upload (each turn uploads the whole utterance), OLED / servos / LED
ring, enclosure.

## Status as of 2026-11-24 18:47

Session model is now wake-gated and verified on hardware.

- The microphone only opens after the ASRPRO wake word: `run_session()` loops
  `record_wav()` until the user says **"小诺同学保持安静"** (or another stop
  phrase) or the session has been idle for 30 s. Without a wake event there is
  no recording, no upload, no background transcription.
- After a stop the firmware enters `quiet_mode`: the UI shows 保持安静 and any
  wake event inside a 3 s guard window is dropped
  (`Wake ignored: 1719 ms of settle time left after "别说了"`), because ASRPRO
  re-fires on its own wake word. Calling the name after the guard reopens the
  session (`Wake name heard; leaving quiet mode`).
- Extra guards: the first turn of a session does not need the name
  (`First turn of the session: accepting without the name`), the follow-up
  window is 12 s / 36 bytes so room chatter is rejected, and filler-only
  transcripts (嗯/啊/哦…) never reach the cloud.
- Firmware `0x143ea0` = 1,326,752 B, 58% free. Evidence:
  `_work\captures\20261124-184700-cloud-turn\serial.log`.

Not verified yet: brightness/layout of the four OLED lines, servo/LED ring,
enclosure.

## Status as of 2026-11-29 (servo + LED strip)

- **Verified:** WS2812B strip works on GPIO18 (data must enter at the `DIN` end; the
  `DO` end stays dark). Three LEDs, RMT-driven, with a boot self-test
  (white/red/green/blue) and state animations: idle warm-orange breath over 6 s
  (2..120), listening green, thinking a blue comet, speaking warm white that
  follows the audio level, quiet dark red, sleep dark blue.
- **Verified:** the animation state machine is wired to the same `ui_state()` that
  drives the OLED, so both always show the same state; the serial log prints
  `motion: state -> ...` on every change.
- **Not verified:** whether the two SG90 servos actually move (GPIO10 pan,
  GPIO11 nod). A boot-time servo sweep was added for a visual check.
- **Bundled build:** 1,349,120 B (`0x149200`), 57% of the app partition free.

## Status as of 2026-11-30 (licensing + font swap)

- **Fonts replaced for licensing:** the OLED atlases in `main/assets/` are now
  rasterised from Noto Sans SC (SIL OFL 1.1, Medium instance, 16 px) and
  Cascadia Mono (SIL OFL 1.1, 14 px) instead of SimHei and Consolas. Bitmap
  sizes are unchanged (238,240 / 14,890 / 1,520 bytes).
- **Licensing:** root `LICENSE` is MIT; `THIRD_PARTY_NOTICES.md` lists the fonts,
  `esp_websocket_client` (Apache-2.0) and ESP-IDF; `licenses/OFL-1.1.txt` holds
  the OFL text.
- **Docs scrubbed:** real LAN addresses in this file and `PROJECT_CONTEXT.md` are
  replaced with `<PC_LAN_IP>` / `<ESP32_LAN_IP>`.
- **Pre-commit secret scan:** `_work/tools/check_secrets.py` (7 rules) reports
  103 tracked files clean; `_work/tools/install_git_hooks.py` installs it as a
  pre-commit hook.
- **Build (not flashed):** 1,349,728 B (`0x149460`), 57% of the app partition free.
- **Outstanding on the user side:** rotate the Wi-Fi password and file the GitHub
  Support removal request; the old commit `e1d5f55` is still readable by SHA.
