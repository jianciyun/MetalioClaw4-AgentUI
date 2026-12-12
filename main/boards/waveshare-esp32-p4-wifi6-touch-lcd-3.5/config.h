#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

// ============================================================
// Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5 板级引脚定义
// 来源：78/xiaozhi-esp32 v2.5.2 官方同板适配（量产验证过的组合）
// 移植到 MetalioClaw4-AgentUI 0.2.0（AI 云机 2026-12-12）
// ============================================================

#define AUDIO_INPUT_SAMPLE_RATE         24000
#define AUDIO_OUTPUT_SAMPLE_RATE        24000

#define AUDIO_INPUT_REFERENCE           true

// I2S 音频（ES8311 codec）
#define AUDIO_I2S_GPIO_MCLK             GPIO_NUM_13
#define AUDIO_I2S_GPIO_WS               GPIO_NUM_10
#define AUDIO_I2S_GPIO_BCLK             GPIO_NUM_12
#define AUDIO_I2S_GPIO_DIN              GPIO_NUM_11
#define AUDIO_I2S_GPIO_DOUT             GPIO_NUM_9

#define AUDIO_CODEC_PA_PIN              GPIO_NUM_53
#define AUDIO_CODEC_I2C_SDA_PIN         GPIO_NUM_7
#define AUDIO_CODEC_I2C_SCL_PIN         GPIO_NUM_8
#define AUDIO_CODEC_ES8311_ADDR         ES8311_CODEC_DEFAULT_ADDR
#define AUDIO_CODEC_ES7210_ADDR         ES7210_CODEC_DEFAULT_ADDR

// 按键（PWR 键走 AXP2101 硬件通路，固件不可见，维持小智同样处理）
#define BOOT_BUTTON_GPIO                GPIO_NUM_35

// 显示（ST7796 SPI 屏，320×480 竖屏）
#define DISPLAY_WIDTH                   (320)
#define DISPLAY_HEIGHT                  (480)
#define PIN_NUM_LCD_RST                 GPIO_NUM_27
#define DISPLAY_BACKLIGHT_PIN           GPIO_NUM_28
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false

// 触摸（FT5x06，I2C）
#define TOUCH_RST_PIN                   GPIO_NUM_29
#define TOUCH_INT_PIN                   GPIO_NUM_50

// 屏幕 SPI
#define LCD_SPI_MOSI_PIN                GPIO_NUM_20
#define LCD_SPI_CLK_PIN                 GPIO_NUM_21
#define LCD_SPI_CS_PIN                  GPIO_NUM_23
#define LCD_SPI_DC_PIN                  GPIO_NUM_26

#define DISPLAY_SWAP_XY                 false
#define DISPLAY_MIRROR_X                true
#define DISPLAY_MIRROR_Y                false

#define DISPLAY_OFFSET_X                0
#define DISPLAY_OFFSET_Y                0

// ----- SDMMC（boards/common/SdCardManager.hpp 编译所需宏）-----
// P4 标准 SDMMC IO 矩阵引脚（微雪板 SD 卡座同款矩阵）。
// 本移植首刷不主动 Mount：无卡/挂载失败仅表现为 UI"无 SD 卡"，不碰硬件安全。
// LDO 通道 4 = P4 片上 LDO 惯例 SD 供电位（EnsurePwrCtrl 仅在 Mount/MSC 时用）。

#define SDMMC_LDO_CHAN_ID               4
#define SDMMC_CLK_PIN                   GPIO_NUM_43
#define SDMMC_CMD_PIN                   GPIO_NUM_44
#define SDMMC_D0_PIN                    GPIO_NUM_39
#define SDMMC_D1_PIN                    GPIO_NUM_40
#define SDMMC_D2_PIN                    GPIO_NUM_41
#define SDMMC_D3_PIN                    GPIO_NUM_42

#endif // _BOARD_CONFIG_H_
