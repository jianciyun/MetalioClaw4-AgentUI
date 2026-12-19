// ============================================================
// Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5 板级实现（AgentUI 0.2.0 移植版）
//
// 血统说明：
//   - 外设初始化（SPI ST7796 屏 / FT5x06 触摸 / ES8311 音频）:
//     取自 78/xiaozhi-esp32 v2.5.2 官方同板适配（量产验证）
//   - Agent 显示通路（LVAdapterDisplay）与 Board 接口:
//     取自 AlayaElla/MetalioClaw4-AgentUI 0.2.0 metalio-claw-4.cc
//
// 首刷版本裁剪范围（聚焦核心链路，降低首轮试错面）：
//   不初始化 SD 卡、摄像头、电量计（这些微雪板上有，但非首刷必需；
//   后续版本按需补齐）
// ============================================================

#include "button.h"
#include "config.h"
#include "wifi_board.h"
#include "audio/codecs/es8311_audio_codec.h"
#include "display/lv_adapter_display.h"
#include "SdCardManager.hpp"
#include "usb_virtual_disk.h"
#include "SdCardManager.hpp"
#include "usb_virtual_disk.h"

#include "esp_lcd_st7796.h"
#include "esp_lcd_touch_ft5x06.h"
#include "esp_lcd_panel_ops.h"

#include <driver/spi_master.h>
#include <driver/i2c_master.h>
#include <esp_log.h>
#include <esp_system.h>
#include <driver/i2c_master.h>
#include <esp_lcd_panel_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "WaveshareP4-3.5"

// ----- metalio 兼容导出 -----
// agent_ui 相机后端 (camera_capture_backend.cc) 无条件引用这两个 extern "C" 符号，
// 调用方对返回值判空使用（设计为可缺省）。本板：panel_io 返回 nullptr 走降级路径；
// i2c 总线返回本板实线（codec/触摸/相机 SCCB 共用 GPIO7/8 总线，相机将来接上即可用）。
static i2c_master_bus_handle_t s_waveshare_p4_i2c_bus = nullptr;
extern "C" esp_lcd_panel_io_handle_t metalio_claw_4_get_panel_io() {
    return nullptr;  // SPI 屏无 DBI panel_io 需重放 DCS，返回空走通用逻辑
}
extern "C" i2c_master_bus_handle_t metalio_claw_4_get_i2c_bus() {
    return s_waveshare_p4_i2c_bus;
}

// 相机后端 (camera_capture_backend.cc:859) 引用 nv3051f 厂商 DCS 重放——该调用被
// metalio_claw_4_get_panel_io() != nullptr 守卫，本板恒返 nullptr 故永不执行；
// 提供存根仅为满足链接，返回不支持即语义等价。
extern "C" esp_err_t esp_lcd_nv3051f_replay_vendor_init(esp_lcd_panel_io_handle_t io) {
    (void)io;
    return ESP_ERR_NOT_SUPPORTED;  // SPI 屏不适用 NV3051F DCS 重放
}

class WaveshareP4Wifi6TouchLcd35 : public WifiBoard {
private:
    i2c_master_bus_handle_t i2c_bus_ = nullptr;

    Display* display_ = nullptr;
    esp_lcd_panel_handle_t panel_handle_ = nullptr;
    esp_lcd_panel_io_handle_t panel_io_handle_ = nullptr;
    esp_lcd_touch_handle_t touch_handle_ = nullptr;

    Button boot_button_;

    // ----- I2C 总线（codec / 触摸共用，I2C_NUM_1, SDA=7 SCL=8）-----
    void InitializeCodecI2c() {
        i2c_master_bus_config_t i2c_bus_cfg = {
            .i2c_port = I2C_NUM_1,
            .sda_io_num = AUDIO_CODEC_I2C_SDA_PIN,
            .scl_io_num = AUDIO_CODEC_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &i2c_bus_));
        s_waveshare_p4_i2c_bus = i2c_bus_;  // 供 metalio 兼容导出（相机 SCCB 等公共路径）
    }

    // ----- ST7796 SPI 屏（小智官方验证组合原样搬移）-----
    void InitializeLcd() {
        esp_lcd_panel_io_handle_t io = nullptr;
        esp_lcd_panel_handle_t disp_panel = nullptr;

        spi_bus_config_t buscfg = {};
        buscfg.sclk_io_num = LCD_SPI_CLK_PIN;
        buscfg.mosi_io_num = LCD_SPI_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = (DISPLAY_WIDTH * DISPLAY_HEIGHT);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.dc_gpio_num = LCD_SPI_DC_PIN;
        io_config.cs_gpio_num = LCD_SPI_CS_PIN;
        io_config.pclk_hz = (80 * 1000 * 1000);
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        io_config.spi_mode = 3;
        io_config.trans_queue_depth = 10;
        // 坑21（第31轮）·相机打开后屏幕不刷新：SPI 屏 12 段（各 25.6KB）PSRAM 画布
        // 每段默认要向内部 RAM 池借 MALLOC_CAP_INTERNAL|DMA 转发缓冲（spi_common
        // spicommon_dma_setup_priv_buffer），相机 CSI/ISP 启动后内部池被挤占 → "Failed
        // to allocate priv TX buffer" 每秒约 30 次连刷、屏幕完全停更。开启
        // psram_dma_direct 后画布段改走 PSRAM 通路：对齐段 EDMA 直接 DMA 零拷贝，
        // 未对齐段也只从 PSRAM 池借转发缓冲（IDF 6.0.2 esp_lcd_io_spi.h 原注释：
        // "no temp buffer and save memory"），任何路径都不再消耗内部 RAM。
        io_config.flags.psram_dma_direct = 1;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                                  &io_config, &io));

        // BGR 元素序（等效小智实测配色序；IDF 6.0.2 已移除 color_space 字段）
        esp_lcd_panel_dev_config_t lcd_dev_config = {
            .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
            .bits_per_pixel = 16,
            .reset_gpio_num = PIN_NUM_LCD_RST,
        };

        ESP_ERROR_CHECK(esp_lcd_new_panel_st7796(io, &lcd_dev_config, &disp_panel));
        ESP_ERROR_CHECK(esp_lcd_panel_reset(disp_panel));
        ESP_ERROR_CHECK(esp_lcd_panel_init(disp_panel));
        ESP_ERROR_CHECK(esp_lcd_panel_invert_color(disp_panel, true));
        esp_lcd_panel_disp_on_off(disp_panel, true);
        // 竖屏方向修正（与小智官方同板一致，触摸方向参数与之配套，勿单独改）
        ESP_ERROR_CHECK(esp_lcd_panel_mirror(disp_panel, true, false));

        panel_io_handle_ = io;
        panel_handle_ = disp_panel;
    }

    // ----- FT5x06 触摸（I2C，不挂 lvgl_port；句柄交 LVAdapterDisplay）-----
    void InitializeTouch() {
        esp_lcd_touch_config_t tp_cfg = {
            .x_max = DISPLAY_WIDTH,
            .y_max = DISPLAY_HEIGHT,
            .rst_gpio_num = TOUCH_RST_PIN,
            // 触摸改轮询模式：esp_lvgl_adapter 的 IRQ 模式依赖 INT 中断信号量触发
            // 读取（with_irq 时仅中断到来才读，实测本板 FT5x06 INT 未触发中断，
            // 触摸完全无响应）。置 NC 后 with_irq=false，每 LVGL 周期(33ms)直接
            // I2C 轮询读取，与小智官方 esp_lvgl_port 路线行为一致（同板量产验证）。
            .int_gpio_num = GPIO_NUM_NC,
            .levels = {
                .reset = 0,
                .interrupt = 0,
            },
            .flags = {
                // 实测校准（第 14 轮 FTdbg 原始坐标采样）：本板 FT5x06 原始输出
                // 本就与屏幕 320x480 竖屏一一对应（左上(28,24)/右下(292,443)）。
                // 小智官方 swap_xy=1+mirror_x=1 组合会把正确坐标再变一道：
                // 下半屏触点 y>320 swap 后 x>320 出屏，表现为“下半无反馈”。
                // 故变换矩阵全部归零，原始坐标直通。
                .swap_xy = 0,
                .mirror_x = 0,
                .mirror_y = 0,
            },
        };

        esp_lcd_panel_io_handle_t tp_io_handle = nullptr;
        esp_lcd_panel_io_i2c_config_t tp_io_config = {};
        tp_io_config.dev_addr = ESP_LCD_TOUCH_IO_I2C_FT5x06_ADDRESS;
        tp_io_config.control_phase_bytes = 1;
        tp_io_config.dc_bit_offset = 0;
        tp_io_config.lcd_cmd_bits = 8;
        tp_io_config.flags.disable_control_phase = 1;
        tp_io_config.scl_speed_hz = 400 * 1000;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c_bus_, &tp_io_config, &tp_io_handle));
        ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_ft5x06(tp_io_handle, &tp_cfg, &touch_handle_));

        // --- 触摸诊断（临时调试代码）：直接 I2C 读 FT5x06 原始寄存器 ---
        // 0xA3 起读 6 字节 FIRMWARE ID；每秒读 0x02 TD_STATUS + 第一点坐标。
        // 按屏时 status 应变为 01~05；恒 0 表示芯片未检测到触摸（硬件/初始化问题）。
        {
            uint8_t id[6] = {0};
            esp_err_t id_err = esp_lcd_panel_io_rx_param(tp_io_handle, 0xA3, id, sizeof(id));
            ESP_LOGI(TAG, "FTdbg: ID(0xA3) err=%d %02X %02X %02X %02X %02X %02X",
                     id_err, id[0], id[1], id[2], id[3], id[4], id[5]);
            uint8_t mode[2] = {0};
            esp_err_t mode_err = esp_lcd_panel_io_rx_param(tp_io_handle, 0x00, mode, sizeof(mode));
            ESP_LOGI(TAG, "FTdbg: MODE(0x00) err=%d %02X %02X", mode_err, mode[0], mode[1]);
            esp_lcd_panel_io_handle_t dbg_io = tp_io_handle;
            xTaskCreate(
                [](void* arg) {
                    auto* io = static_cast<esp_lcd_panel_io_handle_t>(arg);
                    uint8_t pts[11] = {0};
                    uint8_t last = 0xFF;
                    while (true) {
                        esp_err_t e = esp_lcd_panel_io_rx_param(io, 0x02, pts, sizeof(pts));
                        // pts[0]=TD_STATUS(触点数), pts[1..2]=XH/XL, pts[3..4]=YH/YL
                        if (e == ESP_OK && pts[0] != last) {
                            ESP_LOGI("FTdbg", "raw touch status=0x%02X x=%u y=%u",
                                     pts[0],
                                     ((pts[1] & 0x0F) << 8) | pts[2],
                                     ((pts[3] & 0x0F) << 8) | pts[4]);
                            last = pts[0];
                        }
                        vTaskDelay(pdMS_TO_TICKS(250));
                    }
                },
                "ft_dbg", 4096, dbg_io, 5, nullptr);
        }
    }

    // ----- LVGL 显示（AgentUI 通路，接受任意 esp_lcd panel 句柄）-----
    // SPI 屏必须走 esp_lvgl_adapter 的 OTHER 接口 + NONE 撕裂模式：
    // Metalio 默认的 MIPI_DSI + TRIPLE_FULL 依赖 DPI panel frame buffer，
    // SPI 屏没有该 buffer，flush 路径会在 spinlock 上死锁（INT WDT 超时实锤）。
    // 画布高度取整屏高（PSRAM，官方 SPI_WITH_PSRAM 宏同款姿势），PPA 先关求稳。
    void InitializeDisplay() {
        // 画布 40 行（320x40x2=25.6KB/段）：SPI 路径每次 flush 需内部 DMA 转发缓冲，
        // 全屏高 480 行=307KB 单笔会把 MALLOC_CAP_DMA 池打爆（priv TX buffer NO_MEM 实锤）。
        // 40 行=25.6KB 幂等安全，全屏 12 段渲染 ~25fps 够 UI 用。
        display_ = new LVAdapterDisplay(panel_handle_, panel_io_handle_, touch_handle_,
                                        DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                        ESP_LV_ADAPTER_PANEL_IF_OTHER,
                                        ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
                                        40,
                                        false);
    }

    // ----- BOOT 键：彻底退役为纯日志键（任何按压都不做系统动作）-----
    // 背景：板上 BOOT 键（GPIO35）位于屏幕下边缘，拖动下侧轮播条时手掌根部
    // 持续压住/静电耦合拉低 GPIO35 长达 2 秒以上，长按重启语义被连续误触
    // （实测每次重启后 2.7s 内又触发，循环重启）。物理冲突无法用时长阈值规避。
    // 重启需求一律用断电重插；BOOT 键仅留日志供诊断。
    void InitializeButtons() {
        boot_button_.OnClick([]() {
            ESP_LOGI(TAG, "BOOT button clicked (diagnostic only; power-cycle to restart)");
        });
        boot_button_.OnLongPress([]() {
            ESP_LOGI(TAG, "BOOT button long-press (diagnostic only)");
        });
    }

    // ----- SD 卡 + 虚拟 U 盘（第26轮·坑18 补齐）-----
    // 板级首刷时刻意裁剪（聚焦触摸/联网核心链路），现按需补齐：
    //   引脚 SDMMC_CLK/CMD/D0-D3 = GPIO43/44/39/40/41/42（config.h，微雪官方
    //   05_sdmmc 同款）；LDO 通道 4 供 SD VDD（官方 Kconfig default 4 if P4）。
    //   SdCardManager 与 esp-hosted 共享 SDMMC 控制器（slot0 SD / slot1 C6），
    //   挂载失败不致命（卡没插/没格式化仅 UI 提示）。
    //   虚拟 U 盘默认保持 USB Serial/JTAG，在文件 App 点击启用时切 MSC。
    void InitializeSdCard() {
        if (!SdCardManager::GetInstance().Mount()) {
            ESP_LOGW(TAG, "SD card not mounted at boot (card may be absent)");
        }
        UsbVirtualDisk::GetInstance().Init();
    }

public:
    WaveshareP4Wifi6TouchLcd35() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeCodecI2c();
        InitializeLcd();
        InitializeTouch();
        InitializeDisplay();
        InitializeButtons();
        InitializeSdCard();
        GetBacklight()->RestoreBrightness();
        ESP_LOGI(TAG, "Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5 ready (%dx%d)",
                 DISPLAY_WIDTH, DISPLAY_HEIGHT);
    }

    virtual std::string GetBoardType() override {
        return "waveshare-esp32-p4-wifi6-touch-lcd-3.5";
    }

    virtual AudioCodec* GetAudioCodec() override {
        // AgentUI 内置 ES8311 codec 类，构造签名与小智完全一致
        static Es8311AudioCodec audio_codec(
            i2c_bus_,
            I2C_NUM_1,
            AUDIO_INPUT_SAMPLE_RATE,
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_GPIO_MCLK,
            AUDIO_I2S_GPIO_BCLK,
            AUDIO_I2S_GPIO_WS,
            AUDIO_I2S_GPIO_DOUT,
            AUDIO_I2S_GPIO_DIN,
            AUDIO_CODEC_PA_PIN,
            AUDIO_CODEC_ES8311_ADDR,
            true,
            false);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN,
                                      DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }
};

DECLARE_BOARD(WaveshareP4Wifi6TouchLcd35);
