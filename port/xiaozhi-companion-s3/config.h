#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>
#include <driver/uart.h>

// 小诺 · 桌面语音陪伴机器人（ESP32-S3-N16RA8 + 自制载板）
// 采样率必须与服务器协商一致：上行 16 kHz 单声道，下行 24 kHz。
#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// INMP441 单麦走 I2S0，MAX98357A 走 I2S1，两路独立（duplex 会让功放抢占麦克风引脚）。
#define AUDIO_I2S_METHOD_SIMPLEX

#define AUDIO_I2S_MIC_GPIO_WS   GPIO_NUM_5   // INMP441 WS
#define AUDIO_I2S_MIC_GPIO_SCK  GPIO_NUM_4   // INMP441 SCK
#define AUDIO_I2S_MIC_GPIO_DIN  GPIO_NUM_6   // INMP441 SD

#define AUDIO_I2S_SPK_GPIO_DOUT GPIO_NUM_17  // MAX98357A DIN
#define AUDIO_I2S_SPK_GPIO_BCLK GPIO_NUM_15  // MAX98357A BCLK
#define AUDIO_I2S_SPK_GPIO_LRCK GPIO_NUM_16  // MAX98357A LRC

// 我们只引出了 BOOT 键（GPIO0）：长按进配网，短按打断/开始对话。
#define BOOT_BUTTON_GPIO        GPIO_NUM_0

// 1.3 寸 SH1106，128x64，I2C
#define DISPLAY_SDA_PIN GPIO_NUM_8
#define DISPLAY_SCL_PIN GPIO_NUM_9
#define DISPLAY_WIDTH   128
#define DISPLAY_HEIGHT  64
#define SH1106
// 我们的屏装上去是正的，官方 bread 板的 true/true 会转成 180°，这里两个都关掉。
#define DISPLAY_MIRROR_X false
#define DISPLAY_MIRROR_Y false

// ASRPRO 5.04M 离线语音模块：它命中"小诺同学"后从 PA2/TX 发 "WAKE"，
// 经电平转换进 GPIO44；GPIO43 备用（回 ACK 时才会用到）。
#define ASR_WAKE_UART_PORT UART_NUM_1
#define ASR_WAKE_UART_TX   GPIO_NUM_43
#define ASR_WAKE_UART_RX   GPIO_NUM_44
#define ASR_WAKE_UART_BAUD 115200

#endif  // _BOARD_CONFIG_H_
