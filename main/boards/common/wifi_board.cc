#include "wifi_board.h"

#include "application.h"
#include "assets/lang_config.h"
#include "display.h"
#include "settings.h"
#include "system_info.h"

#include <esp_log.h>
#include <esp_network.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <font_awesome.h>
#include <ssid_manager.h>
#include <wifi_configuration_ap.h>
#include <wifi_station.h>
#include "afsk_demod.h"

static const char* TAG = "WifiBoard";

WifiBoard::WifiBoard() {
    Settings settings("wifi", true);
    wifi_config_mode_ = settings.GetInt("force_ap") == 1;
    if (wifi_config_mode_) {
        ESP_LOGI(TAG, "force_ap is set to 1, reset to 0");
        settings.SetInt("force_ap", 0);
    }
}

std::string WifiBoard::GetBoardType() { return "wifi"; }

void WifiBoard::EnterWifiConfigMode() {
    auto& application = Application::GetInstance();
    application.SetDeviceState(kDeviceStateWifiConfiguring);

    auto& wifi_ap = WifiConfigurationAp::GetInstance();
    wifi_ap.SetLanguage(Lang::CODE);
    wifi_ap.SetSsidPrefix("Xiaozhi");
    wifi_ap.Start();

    // Wait 1.5 seconds to display board information
    vTaskDelay(pdMS_TO_TICKS(1500));

    // Display WiFi configuration AP SSID and web server URL
    std::string hint = Lang::Strings::CONNECT_TO_HOTSPOT;
    hint += wifi_ap.GetSsid();
    hint += Lang::Strings::ACCESS_VIA_BROWSER;
    hint += wifi_ap.GetWebServerUrl();

    // Announce WiFi configuration prompt
    application.Alert(Lang::Strings::WIFI_CONFIG_MODE, hint.c_str(), "gear",
                      Lang::Sounds::OGG_WIFICONFIG);

#if CONFIG_USE_ACOUSTIC_WIFI_PROVISIONING
    auto display = Board::GetInstance().GetDisplay();
    auto codec = Board::GetInstance().GetAudioCodec();
    int channel = 1;
    if (codec) {
        channel = codec->input_channels();
    }
    ESP_LOGI(TAG, "Start receiving WiFi credentials from audio, input channels: %d", channel);
    audio_wifi_config::ReceiveWifiCredentialsFromAudio(&application, &wifi_ap, display, channel);
#endif

    // Wait forever until reset after configuration
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

void WifiBoard::StartNetwork() {
    // User can press BOOT button while starting to enter WiFi configuration mode
    // 第19轮恢复：曾屏上“重置配网”写入 force_ap=1 后重启，需在此消费该标志
    if (wifi_config_mode_) {
        EnterWifiConfigMode();
        return;
    }

    // If no WiFi SSID is configured, enter WiFi configuration mode
    auto& ssid_manager = SsidManager::GetInstance();
    auto ssid_list = ssid_manager.GetSsidList();
    if (ssid_list.empty()) {
        // 第19轮恢复：无凭据时进入配网模式（上游源版行为），
        // 启动 Xiaozhi-XXX 热点，手机连热点后浏览器 192.168.4.1 填 WiFi 账号密码；
        // 配网组件保存凭据后自动 esp_restart，重启即走正常 STA 连接路径。
        wifi_config_mode_ = true;
        EnterWifiConfigMode();
        return;
    }

    auto& wifi_station = WifiStation::GetInstance();
    wifi_station.OnScanBegin([this]() {
        auto display = Board::GetInstance().GetDisplay();
        display->ShowNotification(Lang::Strings::SCANNING_WIFI, 30000);
    });
    wifi_station.OnConnect([this](const std::string& ssid) {
        auto display = Board::GetInstance().GetDisplay();
        std::string notification = Lang::Strings::CONNECT_TO;
        notification += ssid;
        notification += "...";
        display->ShowNotification(notification.c_str(), 30000);
    });
    wifi_station.OnConnected([this](const std::string& ssid) {
        auto display = Board::GetInstance().GetDisplay();
        std::string notification = Lang::Strings::CONNECTED_TO;
        notification += ssid;
        display->ShowNotification(notification.c_str(), 30000);
    });
    wifi_station.Start();

    // 第25轮（坑17·隐藏 SSID）：WifiStation 的启动连接依赖扫描列表匹配
    // （HandleScanResult 只把扫描结果里命中 ssid_list 的 AP 入队），隐藏
    // SSID 永不出现于广播扫描结果 → 无限 "Wait for next scan"。此处对已
    // 保存凭据直接发起连接（与配网组件 ConnectToWifi 同款路径：set_config +
    // connect，驱动全信道扫描+定向探测），隐藏网络可达；若直连失败，
    // STA_DISCONNECTED 后 WifiStation 原有重连/扫描兜底照常工作，可见
    // 网络行为不变。
    //
    // 第30轮（坑20）：只直连 [0] 的策略在多网络场景翻车——SsidManager::
    // AddSsid 把新网络 insert 到最前，屏上新加的（可能连不上的）网络会
    // 抢走 [0] 优先权；且单 SSID 被路由器拒连后 5 次重连全失败即死循环。
    // 改为遍历全部已保存 SSID 依次直连（每个 10s 窗口，连上即停），
    // WifiStation 断开重连跟随 wifi_config 自动跟随当前目标。
    if (!ssid_list.empty()) {
        for (size_t i = 0; i < ssid_list.size(); ++i) {
            wifi_config_t direct_cfg = {};
            strlcpy(reinterpret_cast<char*>(direct_cfg.sta.ssid),
                    ssid_list[i].ssid.c_str(), sizeof(direct_cfg.sta.ssid));
            strlcpy(reinterpret_cast<char*>(direct_cfg.sta.password),
                    ssid_list[i].password.c_str(),
                    sizeof(direct_cfg.sta.password));
            direct_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
            esp_err_t direct_err = esp_wifi_set_config(WIFI_IF_STA, &direct_cfg);
            if (direct_err == ESP_OK) {
                direct_err = esp_wifi_connect();
            }
            ESP_LOGI(TAG, "Direct connect to saved SSID %s (%u/%u): %s",
                     ssid_list[i].ssid.c_str(),
                     static_cast<unsigned>(i + 1),
                     static_cast<unsigned>(ssid_list.size()),
                     esp_err_to_name(direct_err));
            if (wifi_station.WaitForConnected(10 * 1000)) {
                break;
            }
            // 换下一个目标前清掉失败尝试（否则 esp_wifi_connect 可能报
            // busy/state 错）
            if (i + 1 < ssid_list.size()) {
                esp_wifi_disconnect();
            }
        }
    }

    // Try to connect to WiFi, if failed, launch the WiFi configuration AP
    if (!wifi_station.WaitForConnected(60 * 1000)) {
        wifi_station.Stop();
        // wifi_config_mode_ = true;
        // EnterWifiConfigMode();
        return;
    }
}

NetworkInterface* WifiBoard::GetNetwork() {
    static EspNetwork network;
    return &network;
}

bool WifiBoard::IsNetworkConnected() const {
    return WifiStation::GetInstance().IsConnected();
}

const char* WifiBoard::GetNetworkStateIcon() {
    if (wifi_config_mode_) {
        return FONT_AWESOME_WIFI;
    }
    auto& wifi_station = WifiStation::GetInstance();
    if (!wifi_station.IsConnected()) {
        return FONT_AWESOME_WIFI_SLASH;
    }
    int8_t rssi = wifi_station.GetRssi();
    if (rssi >= -60) {
        return FONT_AWESOME_WIFI;
    } else if (rssi >= -70) {
        return FONT_AWESOME_WIFI_FAIR;
    } else {
        return FONT_AWESOME_WIFI_WEAK;
    }
}

std::string WifiBoard::GetBoardJson() {
    // Set the board type for OTA
    auto& wifi_station = WifiStation::GetInstance();
    std::string board_json = R"({)";
    board_json += R"("type":")" + std::string(BOARD_TYPE) + R"(",)";
    board_json += R"("name":")" + std::string(BOARD_NAME) + R"(",)";
    if (!wifi_config_mode_) {
        const std::string& ssid = wifi_station.GetSsid();
        if (!ssid.empty()) {
            board_json += R"("ssid":")" + ssid + R"(",)";
        }
        if (wifi_station.IsConnected()) {
            board_json += R"("rssi":)" + std::to_string(wifi_station.GetRssi()) + R"(,)";
            board_json += R"("channel":)" + std::to_string(wifi_station.GetChannel()) + R"(,)";
            board_json += R"("ip":")" + wifi_station.GetIpAddress() + R"(",)";
        }
    }
    board_json += R"("mac":")" + SystemInfo::GetMacAddress() + R"(")";
    board_json += R"(})";
    return board_json;
}

void WifiBoard::SetPowerSaveMode(bool enabled) {
    auto& wifi_station = WifiStation::GetInstance();
    wifi_station.SetPowerSaveMode(enabled);
}

void WifiBoard::ResetWifiConfiguration() {
    // Set a flag and reboot the device to enter the network configuration mode
    {
        Settings settings("wifi", true);
        settings.SetInt("force_ap", 1);
    }
    GetDisplay()->ShowNotification(Lang::Strings::ENTERING_WIFI_CONFIG_MODE);
    vTaskDelay(pdMS_TO_TICKS(1000));
    // Reboot the device
    esp_restart();
}

std::string WifiBoard::GetDeviceStatusJson() {
    /*
     * Return device status JSON
     *
     * The returned JSON structure is as follows:
     * {
     *     "audio_speaker": {
     *         "volume": 70
     *     },
     *     "screen": {
     *         "brightness": 100,
     *         "theme": "light"
     *     },
     *     "battery": {
     *         "level": 50,
     *         "charging": true
     *     },
     *     "network": {
     *         "type": "wifi",
     *         "ssid": "Xiaozhi",
     *         "rssi": -60
     *     },
     *     "chip": {
     *         "temperature": 25
     *     }
     * }
     */
    auto& board = Board::GetInstance();
    auto root = cJSON_CreateObject();

    // Audio speaker
    auto audio_speaker = cJSON_CreateObject();
    auto audio_codec = board.GetAudioCodec();
    if (audio_codec) {
        cJSON_AddNumberToObject(audio_speaker, "volume", audio_codec->output_volume());
    }
    cJSON_AddItemToObject(root, "audio_speaker", audio_speaker);

    // Screen brightness
    auto backlight = board.GetBacklight();
    auto screen = cJSON_CreateObject();
    if (backlight) {
        cJSON_AddNumberToObject(screen, "brightness", backlight->brightness());
    }
    auto display = board.GetDisplay();
    if (display && display->height() > 64) {  // For LCD display only
        auto theme = display->GetTheme();
        if (theme != nullptr) {
            cJSON_AddStringToObject(screen, "theme", theme->name().c_str());
        }
    }
    cJSON_AddItemToObject(root, "screen", screen);

    // Battery
    int battery_level = 0;
    bool charging = false;
    bool discharging = false;
    if (board.GetBatteryLevel(battery_level, charging, discharging)) {
        cJSON* battery = cJSON_CreateObject();
        cJSON_AddNumberToObject(battery, "level", battery_level);
        cJSON_AddBoolToObject(battery, "charging", charging);
        cJSON_AddItemToObject(root, "battery", battery);
    }

    // Network
    auto network = cJSON_CreateObject();
    auto& wifi_station = WifiStation::GetInstance();
    cJSON_AddStringToObject(network, "type", "wifi");
    const std::string& ssid = wifi_station.GetSsid();
    if (!ssid.empty()) {
        cJSON_AddStringToObject(network, "ssid", ssid.c_str());
    }
    if (wifi_station.IsConnected()) {
        int rssi = wifi_station.GetRssi();
        if (rssi >= -60) {
            cJSON_AddStringToObject(network, "signal", "strong");
        } else if (rssi >= -70) {
            cJSON_AddStringToObject(network, "signal", "medium");
        } else {
            cJSON_AddStringToObject(network, "signal", "weak");
        }
    } else {
        cJSON_AddStringToObject(network, "signal", "disconnected");
    }
    cJSON_AddItemToObject(root, "network", network);

    // Chip
    float esp32temp = 0.0f;
    if (board.GetTemperature(esp32temp)) {
        auto chip = cJSON_CreateObject();
        cJSON_AddNumberToObject(chip, "temperature", esp32temp);
        cJSON_AddItemToObject(root, "chip", chip);
    }

    auto json_str = cJSON_PrintUnformatted(root);
    std::string json(json_str);
    cJSON_free(json_str);
    cJSON_Delete(root);
    return json;
}
