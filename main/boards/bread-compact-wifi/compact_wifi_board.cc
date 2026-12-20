#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/oled_display.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "led/single_led.h"
#include "assets/lang_config.h"
#include "settings.h"
#include "remote_mqtt_client.h"
#include "web_server.h"

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_netif_sntp.h>
#include <esp_wifi.h>
#include <ssid_manager.h>
#include <wifi_manager.h>
#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <cJSON.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <atomic>
#include <mutex>
#include <utility>

#ifdef SH1106
#include <esp_lcd_panel_sh1106.h>
#endif

#define TAG "CompactWifiBoard"

class CompactWifiBoard : public WifiBoard {
private:
    i2c_master_bus_handle_t display_i2c_bus_;
    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    Display* display_ = nullptr;
    Button boot_button_;
    Button touch_button_;
    Button volume_up_button_;
    Button volume_down_button_;
    QueueHandle_t motor_command_queue_ = nullptr;
    std::mutex schedule_mutex_;
    std::mutex lamp_mutex_;
    std::unique_ptr<RemoteMqttClient> remote_mqtt_;
    esp_timer_handle_t lamp_blink_timer_ = nullptr;
    std::atomic<bool> light_on_{false};
    std::atomic<int> light_blink_ms_{500};
    bool light_gpio_level_ = false;
    bool time_sync_started_ = false;
    bool is_animated_mode_ = false;

    enum class MotorAction : uint8_t { Stop, Forward, Backward, TurnAround, TurnLeft, TurnRight, Wiggle };

    struct MotorCommand {
        MotorAction action;
        uint32_t duration_ms;
    };

    void InitializeDisplayI2c() {
        i2c_master_bus_config_t bus_config = {
            .i2c_port = (i2c_port_t)0,
            .sda_io_num = DISPLAY_SDA_PIN,
            .scl_io_num = DISPLAY_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &display_i2c_bus_));
    }

    void InitializeSsd1306Display() {
        uint8_t display_address = 0x3C;
        if (i2c_master_probe(display_i2c_bus_, display_address, pdMS_TO_TICKS(100)) != ESP_OK) {
            if (i2c_master_probe(display_i2c_bus_, 0x3D, pdMS_TO_TICKS(100)) == ESP_OK) {
                display_address = 0x3D;
            } else {
                ESP_LOGE(TAG, "No OLED found at I2C addresses 0x3C or 0x3D on SDA=%d SCL=%d",
                         DISPLAY_SDA_PIN, DISPLAY_SCL_PIN);
                display_ = new NoDisplay();
                return;
            }
        }

        // SSD1306 config
        esp_lcd_panel_io_i2c_config_t io_config = {
            .dev_addr = display_address,
            .scl_speed_hz = 100 * 1000,
            .control_phase_bytes = 1,
            .dc_bit_offset = 6,
            .lcd_cmd_bits = 8,
            .lcd_param_bits = 8,
            .on_color_trans_done = nullptr,
            .user_ctx = nullptr,
            .flags = {
                .dc_low_on_data = 0,
                .disable_control_phase = 0,
            },
        };

        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(display_i2c_bus_, &io_config, &panel_io_));

        ESP_LOGI(TAG, "Install SSD1306 driver");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = GPIO_NUM_NC;
        panel_config.bits_per_pixel = 1;

        esp_lcd_panel_ssd1306_config_t ssd1306_config = {
            .height = static_cast<uint8_t>(DISPLAY_HEIGHT),
        };
        panel_config.vendor_config = &ssd1306_config;

#ifdef SH1106
        ESP_ERROR_CHECK(esp_lcd_new_panel_sh1106(panel_io_, &panel_config, &panel_));
#else
        ESP_ERROR_CHECK(esp_lcd_new_panel_ssd1306(panel_io_, &panel_config, &panel_));
#endif
        ESP_LOGI(TAG, "SSD1306 driver installed");

        // Reset the display
        ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_));
        if (esp_lcd_panel_init(panel_) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize display");
            display_ = new NoDisplay();
            return;
        }
        ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_, false));

        // Set the display to on
        ESP_LOGI(TAG, "Turning display on");
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

        display_ = new OledDisplay(panel_io_, panel_, DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
        boot_button_.OnLongPress([this]() {
            ESP_LOGI(TAG, "BOOT button held for 5s, entering WiFi config mode");
            Application::GetInstance().Schedule([this]() {
                auto& app = Application::GetInstance();
                auto state = app.GetDeviceState();
                if (state == kDeviceStateWifiConfiguring) {
                    ESP_LOGI(TAG, "Already in WiFi configuration mode");
                    return;
                }
                if (state == kDeviceStateConnecting || state == kDeviceStateActivating ||
                    state == kDeviceStateFatalError) {
                    if (!app.SetDeviceState(kDeviceStateIdle)) {
                        ESP_LOGE(TAG, "Could not leave current device state for WiFi configuration");
                        return;
                    }
                }
                EnterWifiConfigMode();
            });
        }, 5000);
        touch_button_.OnClick([this]() {
            Application::GetInstance().ToggleChatState();
        });

        volume_up_button_.OnClick([this]() {
            auto codec = GetAudioCodec();
            auto volume = codec->output_volume() + 10;
            if (volume > 100) {
                volume = 100;
            }
            codec->SetOutputVolume(volume);
            GetDisplay()->ShowNotification(Lang::Strings::VOLUME + std::to_string(volume));
        });

        volume_up_button_.OnLongPress([this]() {
            GetAudioCodec()->SetOutputVolume(100);
            GetDisplay()->ShowNotification(Lang::Strings::MAX_VOLUME);
        });

        volume_down_button_.OnClick([this]() {
            auto codec = GetAudioCodec();
            auto volume = codec->output_volume() - 10;
            if (volume < 0) {
                volume = 0;
            }
            codec->SetOutputVolume(volume);
            GetDisplay()->ShowNotification(Lang::Strings::VOLUME + std::to_string(volume));
        });

        volume_down_button_.OnLongPress([this]() {
            GetAudioCodec()->SetOutputVolume(0);
            GetDisplay()->ShowNotification(Lang::Strings::MUTED);
        });
    }

    // 物联网初始化，逐步迁移到 MCP 协议
    cJSON* LoadScheduleItems() {
        Settings settings("schedule");
        auto stored_items = settings.GetString("items", "[]");
        cJSON* items = cJSON_Parse(stored_items.c_str());
        if (!cJSON_IsArray(items)) {
            cJSON_Delete(items);
            items = cJSON_CreateArray();
        }
        return items;
    }

    bool SaveScheduleItems(cJSON* items) {
        CJsonStringUniquePtr json(cJSON_PrintUnformatted(items));
        if (json == nullptr) {
            return false;
        }
        Settings settings("schedule", true);
        settings.SetString("items", json.get());
        return true;
    }

    bool ParseScheduleTime(const std::string& value, time_t& scheduled_at) {
        if (value.size() != 16) {
            return false;
        }

        int year, month, day, hour, minute;
        if (std::sscanf(value.c_str(), "%4d-%2d-%2d %2d:%2d", &year, &month, &day,
                        &hour, &minute) != 5) {
            return false;
        }
        std::tm scheduled_tm = {};
        scheduled_tm.tm_year = year - 1900;
        scheduled_tm.tm_mon = month - 1;
        scheduled_tm.tm_mday = day;
        scheduled_tm.tm_hour = hour;
        scheduled_tm.tm_min = minute;
        scheduled_tm.tm_isdst = -1;
        scheduled_at = std::mktime(&scheduled_tm);

        std::tm verified_tm = {};
        if (scheduled_at == static_cast<time_t>(-1) ||
            localtime_r(&scheduled_at, &verified_tm) == nullptr) {
            return false;
        }
        return verified_tm.tm_year == year - 1900 && verified_tm.tm_mon == month - 1 &&
               verified_tm.tm_mday == day && verified_tm.tm_hour == hour &&
               verified_tm.tm_min == minute;
    }

    ReturnValue AddScheduleItem(const std::string& title, const std::string& time,
                                const std::string& repeat) {
        std::lock_guard<std::mutex> lock(schedule_mutex_);
        time_t scheduled_at;
        if (title.empty() || !ParseScheduleTime(time, scheduled_at)) {
            return std::string("Use a valid local date and time in YYYY-MM-DD HH:MM format");
        }
        if (repeat != "once" && repeat != "daily" && repeat != "weekly") {
            return std::string("repeat must be once, daily, or weekly");
        }

        CJsonUniquePtr items(LoadScheduleItems());
        if (cJSON_GetArraySize(items.get()) >= 12) {
            return std::string("Schedule is full; delete an item before adding another");
        }

        Settings settings("schedule");
        int id = settings.GetInt("next_id", 1);
        CJsonUniquePtr item(cJSON_CreateObject());
        if (item == nullptr || !cJSON_AddNumberToObject(item.get(), "id", id) ||
            !cJSON_AddStringToObject(item.get(), "title", title.c_str()) ||
            !cJSON_AddStringToObject(item.get(), "time", time.c_str()) ||
            !cJSON_AddStringToObject(item.get(), "repeat", repeat.c_str()) ||
            !cJSON_AddNumberToObject(item.get(), "scheduled_at",
                                     static_cast<double>(scheduled_at)) ||
            !cJSON_AddBoolToObject(item.get(), "notified", false) ||
            !cJSON_AddNumberToObject(item.get(), "last_fired_day", 0)) {
            return std::string("Failed to create schedule item");
        }
        cJSON_AddItemToArray(items.get(), item.release());
        if (!SaveScheduleItems(items.get())) {
            return std::string("Failed to save schedule item");
        }
        Settings write_settings("schedule", true);
        write_settings.SetInt("next_id", id + 1);
        return std::string("Saved schedule item ") + std::to_string(id);
    }

    ReturnValue DeleteScheduleItem(int id) {
        std::lock_guard<std::mutex> lock(schedule_mutex_);
        CJsonUniquePtr items(LoadScheduleItems());
        for (int index = 0; index < cJSON_GetArraySize(items.get()); ++index) {
            cJSON* item = cJSON_GetArrayItem(items.get(), index);
            cJSON* item_id = cJSON_GetObjectItem(item, "id");
            if (cJSON_IsNumber(item_id) && item_id->valueint == id) {
                cJSON_DeleteItemFromArray(items.get(), index);
                return SaveScheduleItems(items.get()) ? ReturnValue(true)
                                                      : ReturnValue(std::string("Failed to save schedule list"));
            }
        }
        return std::string("Schedule item not found");
    }

    static std::string UrlEncode(const std::string &value) {
        std::string escaped;
        for (char c : value) {
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                escaped += c;
            } else {
                char buf[4];
                snprintf(buf, sizeof(buf), "%%%02X", (unsigned char)c);
                escaped += buf;
            }
        }
        return escaped;
    }

    void CheckScheduleReminders() {
        std::lock_guard<std::mutex> lock(schedule_mutex_);
        const time_t now = std::time(nullptr);
        if (now < 1735689600) {  // Ignore the unsynchronized clock before 2025.
            return;
        }

        std::tm now_tm = {};
        if (localtime_r(&now, &now_tm) == nullptr) {
            return;
        }
        const int today = (now_tm.tm_year + 1900) * 10000 + (now_tm.tm_mon + 1) * 100 +
                          now_tm.tm_mday;
        CJsonUniquePtr items(LoadScheduleItems());
        bool changed = false;

        for (int index = 0; index < cJSON_GetArraySize(items.get()); ++index) {
            cJSON* item = cJSON_GetArrayItem(items.get(), index);
            cJSON* scheduled_value = cJSON_GetObjectItem(item, "scheduled_at");
            cJSON* title_value = cJSON_GetObjectItem(item, "title");
            cJSON* repeat_value = cJSON_GetObjectItem(item, "repeat");
            if (!cJSON_IsNumber(scheduled_value) && cJSON_IsString(title_value)) {
                cJSON* time_value = cJSON_GetObjectItem(item, "time");
                time_t migrated_time;
                if (cJSON_IsString(time_value) &&
                    ParseScheduleTime(time_value->valuestring, migrated_time) &&
                    cJSON_AddStringToObject(item, "repeat", "once") != nullptr &&
                    cJSON_AddNumberToObject(item, "scheduled_at",
                                            static_cast<double>(migrated_time)) != nullptr &&
                    cJSON_AddBoolToObject(item, "notified", false) != nullptr &&
                    cJSON_AddNumberToObject(item, "last_fired_day", 0) != nullptr) {
                    changed = true;
                }
                continue;
            }
            if (!cJSON_IsNumber(scheduled_value) || !cJSON_IsString(title_value) ||
                !cJSON_IsString(repeat_value)) {
                continue;  // Keep legacy free-form entries, but they cannot trigger reminders.
            }

            const time_t scheduled_at = static_cast<time_t>(scheduled_value->valuedouble);
            if (now < scheduled_at) {
                continue;
            }

            bool due = false;
            if (std::strcmp(repeat_value->valuestring, "once") == 0) {
                cJSON* notified = cJSON_GetObjectItem(item, "notified");
                due = !cJSON_IsTrue(notified);
                if (due) {
                    cJSON_DeleteItemFromObject(item, "notified");
                    cJSON_AddBoolToObject(item, "notified", true);
                    changed = true;
                }
            } else {
                std::tm scheduled_tm = {};
                if (localtime_r(&scheduled_at, &scheduled_tm) == nullptr ||
                    (std::strcmp(repeat_value->valuestring, "weekly") == 0 &&
                     now_tm.tm_wday != scheduled_tm.tm_wday)) {
                    continue;
                }
                const int scheduled_minute = scheduled_tm.tm_hour * 60 + scheduled_tm.tm_min;
                const int current_minute = now_tm.tm_hour * 60 + now_tm.tm_min;
                cJSON* last_fired = cJSON_GetObjectItem(item, "last_fired_day");
                const int previous_day = cJSON_IsNumber(last_fired) ? last_fired->valueint : 0;
                due = current_minute >= scheduled_minute && previous_day != today;
                if (due) {
                    if (last_fired != nullptr) {
                        cJSON_SetNumberValue(last_fired, today);
                    } else {
                        cJSON_AddNumberToObject(item, "last_fired_day", today);
                    }
                    changed = true;
                }
            }

            if (due) {
                std::string title = title_value->valuestring;
                std::string notification = std::string("Đến giờ: ") + title;
                
                Application::GetInstance().Schedule([notification = std::move(notification)]() {

                    auto* display = Board::GetInstance().GetDisplay();
                    if (display != nullptr) {
                        display->ShowNotification(notification, 10000);
                    }
                    
                    BaseType_t result = xTaskCreate(
                        [](void*) {
                            constexpr AudioTone melody[] = {
                                // ===== MOTIF MO DAU =====
                                {659, 280}, {0, 42}, {622, 280}, {0, 42}, {659, 280}, {0, 42}, {622, 280}, {0, 42}, {659, 280}, {0, 42},
                                {494, 350}, {0, 52}, {587, 350}, {0, 52}, {523, 350}, {0, 52}, {440, 600}, {0, 90},
                                {0, 250},

                                // ===== LAP MOTIF =====
                                {659, 280}, {0, 42}, {622, 280}, {0, 42}, {659, 280}, {0, 42}, {622, 280}, {0, 42}, {659, 280}, {0, 42},
                                {494, 350}, {0, 52}, {587, 350}, {0, 52}, {523, 350}, {0, 52}, {440, 600}, {0, 90},
                                {0, 250},

                                // ===== BIEN TAU =====
                                {659, 250}, {0, 37}, {698, 250}, {0, 37}, {784, 300}, {0, 45}, {880, 450}, {0, 67},
                                {784, 250}, {0, 37}, {698, 250}, {0, 37}, {659, 450}, {0, 67},
                                {0, 150},
                                {659, 250}, {0, 37}, {622, 250}, {0, 37}, {659, 250}, {0, 37}, {622, 250}, {0, 37},
                                {494, 350}, {0, 52}, {587, 350}, {0, 52}, {523, 350}, {0, 52}, {440, 700}, {0, 105},
                                {0, 300},

                                // ===== KET =====
                                {659, 300}, {0, 45}, {784, 300}, {0, 45}, {880, 500}, {0, 75},
                                {659, 300}, {0, 45}, {523, 300}, {0, 45}, {440, 900}, {0, 135}
                            };
                            std::vector<AudioTone> tones(
                                melody, melody + sizeof(melody) / sizeof(melody[0]));
                            Application::GetInstance().GetAudioService().PlayToneSequence(tones);
                            vTaskDelete(nullptr);
                        },
                        "schedule_alarm", 4096, nullptr, 2, nullptr);
                });
            }
        }

        if (changed) {
            SaveScheduleItems(items.get());
        }
    }

    static void ReminderMonitorTask(void* arg) {
        auto* board = static_cast<CompactWifiBoard*>(arg);
        while (true) {
            vTaskDelay(pdMS_TO_TICKS(10000));
            board->CheckScheduleReminders();
        }
    }

    void InitializeTimeSync() {
        esp_sntp_config_t sntp_config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        esp_err_t result = esp_netif_sntp_init(&sntp_config);
        if (result != ESP_OK) {
            ESP_LOGW(TAG, "SNTP initialization failed: %s", esp_err_to_name(result));
        } else {
            time_sync_started_ = true;
        }
    }

    void InitializeScheduleReminders() {
        setenv("TZ", "ICT-7", 1);  // Asia/Bangkok (UTC+7, no daylight saving time).
        tzset();

        BaseType_t result_task = xTaskCreate(ReminderMonitorTask, "schedule_reminders", 4096,
                                             this, 2, nullptr);
        if (result_task != pdPASS) {
            ESP_LOGE(TAG, "Failed to start schedule reminder task");
        }
    }

    static void LampBlinkTimerCallback(void* arg) {
        auto* board = static_cast<CompactWifiBoard*>(arg);
        if (board == nullptr || !board->light_on_.load(std::memory_order_relaxed)) {
            return;
        }
        std::lock_guard<std::mutex> lock(board->lamp_mutex_);
        board->light_gpio_level_ = !board->light_gpio_level_;
        gpio_set_level(LAMP_GPIO, board->light_gpio_level_ ? 1 : 0);
    }

    void InitializeLamp() {
        gpio_config_t lamp_config = {
            .pin_bit_mask = (1ULL << LAMP_GPIO),
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&lamp_config));
        gpio_set_level(LAMP_GPIO, 0);

        esp_timer_create_args_t timer_args = {
            .callback = &CompactWifiBoard::LampBlinkTimerCallback,
            .arg = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "lamp_blink",
            .skip_unhandled_events = true,
        };
        ESP_ERROR_CHECK(esp_timer_create(&timer_args, &lamp_blink_timer_));
    }

    bool SetLightState(bool on, int blink_ms) {
        int clamped_ms = blink_ms;
        if (clamped_ms < 100) clamped_ms = 100;
        if (clamped_ms > 5000) clamped_ms = 5000;

        std::lock_guard<std::mutex> lock(lamp_mutex_);
        light_blink_ms_.store(clamped_ms, std::memory_order_relaxed);
        light_on_.store(on, std::memory_order_relaxed);

        if (lamp_blink_timer_ != nullptr) {
            esp_timer_stop(lamp_blink_timer_);
        }

        if (on) {
            light_gpio_level_ = true;
            gpio_set_level(LAMP_GPIO, 1);
            if (lamp_blink_timer_ != nullptr) {
                esp_timer_start_periodic(lamp_blink_timer_,
                                         static_cast<uint64_t>(clamped_ms) * 1000ULL);
            }
            ESP_LOGI(TAG, "Lamp ON (blinking every %d ms)", clamped_ms);
        } else {
            light_gpio_level_ = false;
            gpio_set_level(LAMP_GPIO, 0);
            ESP_LOGI(TAG, "Lamp OFF");
        }
        return true;
    }

    void InitializeTools() {
        auto& mcp_server = McpServer::GetInstance();
        mcp_server.AddTool(
            "self.lamp.get_state", "Get the power state and blink interval of the lamp",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                return std::string("{\"power\": ") +
                       (light_on_.load(std::memory_order_relaxed) ? "true" : "false") +
                       ", \"blink_ms\": " +
                       std::to_string(light_blink_ms_.load(std::memory_order_relaxed)) + "}";
            });
        mcp_server.AddTool(
            "self.lamp.turn_on", "Turn on the lamp in blinking mode (bật đèn nhấp nháy)",
            PropertyList({Property("blink_ms", kPropertyTypeInteger, 500, 100, 5000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return SetLightState(true, properties["blink_ms"].value<int>());
            });
        mcp_server.AddTool(
            "self.lamp.turn_off", "Turn off the lamp", PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                return SetLightState(false, light_blink_ms_.load(std::memory_order_relaxed));
            });
        mcp_server.AddTool(
            "self.schedule.add",
            "Remember and remind about an item at local Bangkok time. Format: YYYY-MM-DD HH:MM. "
            "repeat: once, daily, or weekly.",
            PropertyList({Property("title", kPropertyTypeString).SetMaxLength(96),
                          Property("time", kPropertyTypeString).SetMaxLength(16),
                          Property("repeat", kPropertyTypeString, "once")}),
            [this](const PropertyList& properties) -> ReturnValue {
                return AddScheduleItem(properties["title"].value<std::string>(),
                                       properties["time"].value<std::string>(),
                                       properties["repeat"].value<std::string>());
            });
        mcp_server.AddTool(
            "self.schedule.list", "List remembered schedule items and their IDs.", PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                std::lock_guard<std::mutex> lock(schedule_mutex_);
                CJsonUniquePtr items(LoadScheduleItems());
                CJsonStringUniquePtr json(cJSON_PrintUnformatted(items.get()));
                return json != nullptr ? ReturnValue(std::string(json.get()))
                                       : ReturnValue(std::string("[]"));
            });
        mcp_server.AddTool(
            "self.schedule.delete", "Delete a remembered schedule item by ID.",
            PropertyList({Property("id", kPropertyTypeInteger, 1, 2147483647)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return DeleteScheduleItem(properties["id"].value<int>());
            });
        mcp_server.AddTool(
            "self.display.set_emotion_mode",
            "Choose default emotion icon or animated blinking eyes. mode: default or animated; "
            "interval_ms controls the base blink interval.",
            PropertyList({Property("mode", kPropertyTypeString),
                          Property("interval_ms", kPropertyTypeInteger, 4000, 500, 30000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                auto mode = properties["mode"].value<std::string>();
                auto* display = static_cast<OledDisplay*>(GetDisplay());
                if (display == nullptr || !display->SetEmotionMode(
                                              mode,
                                              properties["interval_ms"].value<int>())) {
                    return std::string("Invalid mode; use default or animated");
                }
                is_animated_mode_ = (mode == "animated");
                return true;
            });

        mcp_server.AddTool(
            "self.chassis.move_forward",
            "Drive both wheels forward for duration_ms milliseconds (tiến thẳng trong thời gian yêu cầu).",
            PropertyList({Property("duration_ms", kPropertyTypeInteger, 1000, 100, 10000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return QueueMotorCommand(MotorAction::Forward,
                                         properties["duration_ms"].value<int>());
            });
        mcp_server.AddTool(
            "self.chassis.move_backward",
            "Drive both wheels backward for duration_ms milliseconds (lùi trong thời gian yêu cầu).",
            PropertyList({Property("duration_ms", kPropertyTypeInteger, 1000, 100, 10000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return QueueMotorCommand(MotorAction::Backward,
                                         properties["duration_ms"].value<int>());
            });
        mcp_server.AddTool(
            "self.chassis.turn_around",
            "Turn in place approximately 360 degrees (quay tại chỗ một vòng). Calibrate duration_ms.",
            PropertyList({Property("duration_ms", kPropertyTypeInteger,
                                   MOTOR_TURN_360_DURATION_MS, 100, 10000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return QueueMotorCommand(MotorAction::TurnAround,
                                         properties["duration_ms"].value<int>());
            });
        mcp_server.AddTool(
            "self.chassis.turn_left",
            "Turn left (quay trái, ngó sang trái).",
            PropertyList({Property("duration_ms", kPropertyTypeInteger, 500, 100, 10000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return QueueMotorCommand(MotorAction::TurnLeft,
                                         properties["duration_ms"].value<int>());
            });
        mcp_server.AddTool(
            "self.chassis.turn_right",
            "Turn right (quay phải, ngó sang phải).",
            PropertyList({Property("duration_ms", kPropertyTypeInteger, 500, 100, 10000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return QueueMotorCommand(MotorAction::TurnRight,
                                         properties["duration_ms"].value<int>());
            });
        mcp_server.AddTool(
            "self.chassis.wiggle",
            "Wiggle/shake left and right to show excitement (lắc lắc ngó nghiêng xe qua lại liên tục để thể hiện sự sinh động/vui vẻ).",
            PropertyList({Property("duration_ms", kPropertyTypeInteger, 2000, 500, 10000)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return QueueMotorCommand(MotorAction::Wiggle,
                                         properties["duration_ms"].value<int>());
            });
        mcp_server.AddTool("self.chassis.stop", "Stop both wheels immediately (dừng bánh xe).", PropertyList(),
                           [this](const PropertyList&) -> ReturnValue {
                               return QueueMotorCommand(MotorAction::Stop, 0);
                           });

        mcp_server.AddTool(
            "self.music.list",
            "Get the list of available music (.ogg) files from the user's Github repository (tomhumvlog-dotcom/xiaozhi-music).",
            PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                esp_http_client_config_t config = {
                    .url = "https://api.github.com/repos/tomhumvlog-dotcom/xiaozhi-music/git/trees/main?recursive=1",
                    .cert_pem = nullptr,
                    .crt_bundle_attach = esp_crt_bundle_attach,
                };
                esp_http_client_handle_t client = esp_http_client_init(&config);
                if (!client) return std::string("Failed to init HTTP client");
                esp_http_client_set_header(client, "User-Agent", "XiaoZhi-ESP32");
                
                esp_err_t err = esp_http_client_open(client, 0);
                if (err != ESP_OK) {
                    esp_http_client_cleanup(client);
                    return std::string("Failed to open HTTP connection");
                }
                esp_http_client_fetch_headers(client);
                std::string response;
                char buffer[512];
                int read_len;
                while ((read_len = esp_http_client_read(client, buffer, sizeof(buffer))) > 0) {
                    response.append(buffer, read_len);
                }
                esp_http_client_cleanup(client);
                
                cJSON* root = cJSON_Parse(response.c_str());
                if (!root) return std::string("Failed to parse Github JSON");
                cJSON* tree = cJSON_GetObjectItem(root, "tree");
                std::string songs = "Available songs:\n";
                if (cJSON_IsArray(tree)) {
                    cJSON* item;
                    cJSON_ArrayForEach(item, tree) {
                        cJSON* path = cJSON_GetObjectItem(item, "path");
                        if (cJSON_IsString(path) && (strstr(path->valuestring, ".ogg") || strstr(path->valuestring, ".opus"))) {
                            songs += std::string("- ") + path->valuestring + "\n";
                        }
                    }
                }
                cJSON_Delete(root);
                return songs;
            });

        mcp_server.AddTool(
            "self.music.play",
            "Play a specific OGG music file from the user's Github repository (tomhumvlog-dotcom/xiaozhi-music).",
            PropertyList({Property("filename", kPropertyTypeString, "Filename exactly as returned by self.music.list, e.g. noi_nay_co_anh.ogg")}),
            [this](const PropertyList& properties) -> ReturnValue {
                std::string filename = properties["filename"].value<std::string>();
                std::string url = "https://raw.githubusercontent.com/tomhumvlog-dotcom/xiaozhi-music/main/" + filename;
                Application::GetInstance().StartNotification(url, {});
                return true;
            });
        mcp_server.AddTool(
            "self.camera.identify_webcam",
            "Capture an image from the computer webcam connected to the XiaoZhi MQTT web page and "
            "identify objects using the local detection API. Use this when the user asks what an "
            "object is or asks you to look at something. The web page must be open, connected to "
            "MQTT, and allowed to use the webcam.",
            PropertyList({Property("question", kPropertyTypeString, "What is in this image?")}),
            [this](const PropertyList& properties) -> ToolResult {
                if (remote_mqtt_ == nullptr) {
                    return std::unexpected("Remote MQTT is not initialized");
                }
                return remote_mqtt_->DetectObjects(
                    properties["question"].value<std::string>());
            });
    }

    bool QueueMotorCommand(MotorAction action, int duration_ms) {
        if (motor_command_queue_ == nullptr) {
            ESP_LOGE(TAG, "QueueMotorCommand failed: queue is null");
            return false;
        }

        ESP_LOGI(TAG, "QueueMotorCommand action=%d duration_ms=%d", static_cast<int>(action),
                 duration_ms);
        MotorCommand command = {action, static_cast<uint32_t>(duration_ms)};
        return xQueueOverwrite(motor_command_queue_, &command) == pdPASS;
    }

    static void SetMotorInputs(int m1_in1, int m1_in2, int m2_in1, int m2_in2) {
        gpio_set_level(MOTOR_M1_IN1_GPIO, m1_in1);
        gpio_set_level(MOTOR_M1_IN2_GPIO, m1_in2);
        gpio_set_level(MOTOR_M2_IN1_GPIO, m2_in1);
        gpio_set_level(MOTOR_M2_IN2_GPIO, m2_in2);
    }

    static void MotorControlTask(void* arg) {
        auto* board = static_cast<CompactWifiBoard*>(arg);
        MotorAction current_action = MotorAction::Stop;
        TickType_t deadline = 0;
        bool wiggle_state = false;
        TickType_t next_wiggle_toggle = 0;
        TickType_t next_random_wiggle =
            xTaskGetTickCount() + pdMS_TO_TICKS(5000 + (esp_random() % 15000));
        int last_gaze = 0;

        while (true) {
            MotorCommand command;
            TickType_t now = xTaskGetTickCount();

            // Default wait is 100ms so we can poll gaze changes
            TickType_t wait_ticks = pdMS_TO_TICKS(100);

            if (current_action != MotorAction::Stop) {
                if (current_action == MotorAction::Wiggle) {
                    TickType_t earliest = (deadline < next_wiggle_toggle) ? deadline : next_wiggle_toggle;
                    wait_ticks = (earliest > now) ? (earliest - now) : 0;
                } else {
                    wait_ticks = (deadline > now) ? (deadline - now) : 0;
                }
            }

            // Limit wait to 100ms for polling gaze
            if (wait_ticks > pdMS_TO_TICKS(100)) {
                wait_ticks = pdMS_TO_TICKS(100);
            }

            if (xQueueReceive(board->motor_command_queue_, &command, wait_ticks) == pdPASS) {
                current_action = command.action;
                now = xTaskGetTickCount();
                deadline = now + pdMS_TO_TICKS(command.duration_ms);
                next_random_wiggle = now + pdMS_TO_TICKS(command.duration_ms) +
                                     pdMS_TO_TICKS(5000 + (esp_random() % 15000));
                ESP_LOGI(TAG, "MotorControlTask exec action=%d duration_ms=%lu",
                         static_cast<int>(current_action),
                         static_cast<unsigned long>(command.duration_ms));
                if (current_action == MotorAction::Wiggle) {
                    wiggle_state = false;
                    next_wiggle_toggle = now + pdMS_TO_TICKS(150);
                    SetMotorInputs(1, 0, 0, 1);
                } else {
                    switch (current_action) {
                        case MotorAction::Forward:
                            SetMotorInputs(0, 1, 0, 1);
                            break;
                        case MotorAction::Backward:
                            SetMotorInputs(1, 0, 1, 0);
                            break;
                        case MotorAction::TurnAround:
                        case MotorAction::TurnLeft:
                            SetMotorInputs(1, 0, 0, 1);
                            break;
                        case MotorAction::TurnRight:
                            SetMotorInputs(0, 1, 1, 0);
                            break;
                        case MotorAction::Stop:
                        default:
                            SetMotorInputs(0, 0, 0, 0);
                            break;
                    }
                }
            } else if (current_action != MotorAction::Stop) {
                now = xTaskGetTickCount();
                if (now >= deadline) {
                    current_action = MotorAction::Stop;
                    SetMotorInputs(0, 0, 0, 0);
                    next_random_wiggle = now + pdMS_TO_TICKS(5000 + (esp_random() % 15000));
                } else if (current_action == MotorAction::Wiggle && now >= next_wiggle_toggle) {
                    wiggle_state = !wiggle_state;
                    next_wiggle_toggle = now + pdMS_TO_TICKS(150);
                    if (wiggle_state) {
                        SetMotorInputs(0, 1, 1, 0);
                    } else {
                        SetMotorInputs(1, 0, 0, 1);
                    }
                }
            } else if (Application::GetInstance().GetDeviceState() == kDeviceStateIdle) {
                // Poll gaze offset only when an OLED display is active
                auto* base_display = board->GetDisplay();
                if (base_display != nullptr && base_display->IsMonochrome()) {
                    auto* display = static_cast<OledDisplay*>(base_display);
                    int current_gaze = display->GetGazeOffsetX();
                    if (current_gaze != last_gaze) {
                        last_gaze = current_gaze;
                        if (current_gaze < 0) {
                            // Look left -> Turn Left briefly
                            current_action = MotorAction::TurnLeft;
                            now = xTaskGetTickCount();
                            deadline = now + pdMS_TO_TICKS(150);
                            SetMotorInputs(1, 0, 0, 1);
                        } else if (current_gaze > 0) {
                            // Look right -> Turn Right briefly
                            current_action = MotorAction::TurnRight;
                            now = xTaskGetTickCount();
                            deadline = now + pdMS_TO_TICKS(150);
                            SetMotorInputs(0, 1, 1, 0);
                        }
                    }
                }

                now = xTaskGetTickCount();
                if (now >= next_random_wiggle && current_action == MotorAction::Stop) {
                    current_action = MotorAction::Wiggle;
                    deadline = now + pdMS_TO_TICKS(1000); // Wiggle for 1 second
                    wiggle_state = false;
                    next_wiggle_toggle = now + pdMS_TO_TICKS(150);
                    SetMotorInputs(1, 0, 0, 1);
                }
            } else {
                next_random_wiggle = xTaskGetTickCount() + pdMS_TO_TICKS(5000 + (esp_random() % 15000));
            }
        }
    }

    void InitializeMotors() {
        gpio_config_t motor_gpio_config = {
            .pin_bit_mask = (1ULL << MOTOR_M1_IN1_GPIO) | (1ULL << MOTOR_M1_IN2_GPIO) |
                            (1ULL << MOTOR_M2_IN1_GPIO) | (1ULL << MOTOR_M2_IN2_GPIO),
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&motor_gpio_config));
        SetMotorInputs(0, 0, 0, 0);

        motor_command_queue_ = xQueueCreate(1, sizeof(MotorCommand));
        if (motor_command_queue_ == nullptr) {
            ESP_LOGE(TAG, "Failed to create motor command queue");
            return;
        }

        BaseType_t result =
            xTaskCreate(MotorControlTask, "motor_control", 4096, this, 3, nullptr);
        if (result != pdPASS) {
            ESP_LOGE(TAG, "Failed to start motor control task");
        } else {
            ESP_LOGI(TAG, "Motors initialized on GPIOs %d,%d,%d,%d",
                     MOTOR_M1_IN1_GPIO, MOTOR_M1_IN2_GPIO, MOTOR_M2_IN1_GPIO, MOTOR_M2_IN2_GPIO);
        }
    }

    int ResolveWifiIndex(int index, const std::string& ssid) {
        auto list = SsidManager::GetInstance().GetSsidList();
        if (index >= 0 && index < static_cast<int>(list.size())) {
            return index;
        }
        if (!ssid.empty()) {
            for (size_t i = 0; i < list.size(); ++i) {
                if (list[i].ssid == ssid) {
                    return static_cast<int>(i);
                }
            }
        }
        return -1;
    }

    void InitializeRemoteMqtt() {
        RemoteMqttCallbacks callbacks;
        callbacks.on_chassis = [this](const std::string& action, int duration_ms) {
            return ControlChassis(action, duration_ms);
        };
        callbacks.on_light = [this](bool on, int blink_ms) {
            return SetLightState(on, blink_ms > 0 ? blink_ms
                                                  : light_blink_ms_.load(std::memory_order_relaxed));
        };
        callbacks.is_light_on = [this]() { return light_on_.load(std::memory_order_relaxed); };
        callbacks.get_light_blink_ms = [this]() {
            return light_blink_ms_.load(std::memory_order_relaxed);
        };
        callbacks.on_display_mode = [this](const std::string& mode, int interval_ms) {
            auto* base_display = GetDisplay();
            if (base_display == nullptr || !base_display->IsMonochrome()) {
                return false;
            }
            auto* oled = static_cast<OledDisplay*>(base_display);
            if (!oled->SetEmotionMode(mode, static_cast<uint32_t>(interval_ms))) {
                return false;
            }
            is_animated_mode_ = (mode == "animated");
            return true;
        };
        callbacks.is_animated_mode = [this]() { return is_animated_mode_; };
        callbacks.on_schedule_list = [this]() {
            std::lock_guard<std::mutex> lock(schedule_mutex_);
            CJsonUniquePtr items(LoadScheduleItems());
            CJsonStringUniquePtr json(cJSON_PrintUnformatted(items.get()));
            return json != nullptr ? std::string(json.get()) : std::string("[]");
        };
        callbacks.on_schedule_add = [this](const std::string& title, const std::string& time,
                                           const std::string& repeat, bool& ok) -> std::string {
            ReturnValue result = AddScheduleItem(title, time, repeat);
            if (auto* msg = std::get_if<std::string>(&result)) {
                ok = (msg->rfind("Saved schedule item ", 0) == 0);
                return *msg;
            }
            ok = false;
            return "Unexpected result";
        };
        callbacks.on_schedule_delete = [this](int id, bool& ok) -> std::string {
            ReturnValue result = DeleteScheduleItem(id);
            if (auto* flag = std::get_if<bool>(&result)) {
                ok = *flag;
                return ok ? "Deleted schedule item" : "Failed to delete schedule item";
            }
            ok = false;
            if (auto* msg = std::get_if<std::string>(&result)) {
                return *msg;
            }
            return "Failed to delete schedule item";
        };
        callbacks.on_schedule_replace = [this](const std::string& items_json) {
            std::lock_guard<std::mutex> lock(schedule_mutex_);
            CJsonUniquePtr arr(cJSON_Parse(items_json.c_str()));
            if (arr == nullptr || !cJSON_IsArray(arr.get())) {
                return false;
            }
            return SaveScheduleItems(arr.get());
        };
        callbacks.on_wifi_scan = []() -> std::string {
            wifi_scan_config_t scan_config = {};
            scan_config.show_hidden = false;
            scan_config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
            if (esp_wifi_scan_start(&scan_config, true) != ESP_OK) {
                return "[]";
            }
            uint16_t ap_count = 0;
            esp_wifi_scan_get_ap_num(&ap_count);
            CJsonUniquePtr arr(cJSON_CreateArray());
            if (arr != nullptr && ap_count > 0) {
                if (ap_count > 20) ap_count = 20;
                std::vector<wifi_ap_record_t> records(ap_count);
                if (esp_wifi_scan_get_ap_records(&ap_count, records.data()) == ESP_OK) {
                    for (uint16_t i = 0; i < ap_count; ++i) {
                        cJSON* obj = cJSON_CreateObject();
                        if (obj != nullptr) {
                            cJSON_AddStringToObject(obj, "ssid",
                                                    reinterpret_cast<const char*>(records[i].ssid));
                            cJSON_AddNumberToObject(obj, "rssi", records[i].rssi);
                            cJSON_AddItemToArray(arr.get(), obj);
                        }
                    }
                }
            }
            CJsonStringUniquePtr printed(arr != nullptr ? cJSON_PrintUnformatted(arr.get()) : nullptr);
            return printed != nullptr ? std::string(printed.get()) : std::string("[]");
        };
        callbacks.on_wifi_add = [](const std::string& ssid, const std::string& password,
                                   std::string& msg) -> bool {
            if (ssid.empty() || ssid.size() > 32) {
                msg = "Invalid SSID";
                return false;
            }
            if (password.size() > 64) {
                msg = "Password too long";
                return false;
            }
            SsidManager::GetInstance().AddSsid(ssid, password);
            msg = "Saved Wi-Fi: " + ssid;
            return true;
        };
        callbacks.on_wifi_select = [this](int index, const std::string& ssid,
                                          std::string& msg) -> bool {
            int resolved = ResolveWifiIndex(index, ssid);
            if (resolved < 0) {
                msg = "Saved Wi-Fi not found";
                return false;
            }
            SsidManager::GetInstance().SetDefaultSsid(resolved);
            msg = "Selected default Wi-Fi; rebooting to connect";
            return true;
        };
        callbacks.on_wifi_delete = [this](int index, const std::string& ssid,
                                          std::string& msg) -> bool {
            int resolved = ResolveWifiIndex(index, ssid);
            if (resolved < 0) {
                msg = "Saved Wi-Fi not found";
                return false;
            }
            SsidManager::GetInstance().RemoveSsid(resolved);
            msg = "Deleted saved Wi-Fi";
            return true;
        };
        callbacks.on_wifi_config_mode = [this]() { RequestWifiConfigMode(); };
        remote_mqtt_ = std::make_unique<RemoteMqttClient>(std::move(callbacks));
    }

public:
    ~CompactWifiBoard() override {
        if (lamp_blink_timer_ != nullptr) {
            esp_timer_stop(lamp_blink_timer_);
            esp_timer_delete(lamp_blink_timer_);
            lamp_blink_timer_ = nullptr;
        }
    }

    void RequestWifiConfigMode() override {
        Application::GetInstance().Schedule([this]() {
            auto& app = Application::GetInstance();
            auto state = app.GetDeviceState();
            if (state == kDeviceStateWifiConfiguring) {
                return;
            }
            if (state == kDeviceStateConnecting || state == kDeviceStateActivating ||
                state == kDeviceStateFatalError) {
                if (!app.SetDeviceState(kDeviceStateIdle)) {
                    ESP_LOGE(TAG, "Failed to transition to idle before WiFi config mode");
                    return;
                }
            }
            EnterWifiConfigMode();
        });
    }

    void SetNetworkEventCallback(NetworkEventCallback callback) override {
        WifiBoard::SetNetworkEventCallback(
            [this, callback = std::move(callback)](NetworkEvent event,
                                                   const std::string& data) {
                if (event == NetworkEvent::Connected) {
                    Application::GetInstance().Schedule(
                        []() { WebServer::GetInstance().Start(80); });
                    if (!time_sync_started_) {
                        InitializeTimeSync();
                    }
                    if (remote_mqtt_) {
                        remote_mqtt_->OnNetworkConnected();
                    }
                } else if (event == NetworkEvent::Disconnected) {
                    if (remote_mqtt_) {
                        remote_mqtt_->OnNetworkDisconnected();
                    }
                } else if (event == NetworkEvent::WifiConfigModeEnter) {
                    if (remote_mqtt_) {
                        remote_mqtt_->OnNetworkDisconnected();
                    }
                    // Avoid port 80 conflict with WifiManager's captive portal while keeping
                    // Offline AP robot control available at http://192.168.4.1:8080
                    Application::GetInstance().Schedule(
                        []() { WebServer::GetInstance().RestartOnPort(8080); });
                } else if (event == NetworkEvent::WifiConfigModeExit) {
                    Application::GetInstance().Schedule([]() { WebServer::GetInstance().Stop(); });
                }
                if (callback) {
                    callback(event, data);
                }
            });
    }

    CompactWifiBoard() :
        boot_button_(BOOT_BUTTON_GPIO, false, 5000),
        touch_button_(TOUCH_BUTTON_GPIO, true), // TTP223 default is active high
        volume_up_button_(VOLUME_UP_BUTTON_GPIO),
        volume_down_button_(VOLUME_DOWN_BUTTON_GPIO) {
        InitializeDisplayI2c();
        InitializeSsd1306Display();
        InitializeButtons();
        InitializeLamp();
        InitializeTools();
        InitializeMotors();
        InitializeScheduleReminders();
        InitializeRemoteMqtt();
    }

    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
#ifdef AUDIO_I2S_METHOD_SIMPLEX
        static NoAudioCodecSimplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT, AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN);
#else
        static NoAudioCodecDuplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS, AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN);
#endif
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual bool ControlChassis(const std::string& action, int duration_ms) override {
        if (action == "stop") {
            return QueueMotorCommand(MotorAction::Stop, 0);
        }
        int clamped_ms = duration_ms;
        if (clamped_ms < 100) clamped_ms = 100;
        if (clamped_ms > 10000) clamped_ms = 10000;

        if (action == "forward") {
            return QueueMotorCommand(MotorAction::Forward, clamped_ms);
        } else if (action == "backward") {
            return QueueMotorCommand(MotorAction::Backward, clamped_ms);
        } else if (action == "left") {
            return QueueMotorCommand(MotorAction::TurnLeft, clamped_ms);
        } else if (action == "right") {
            return QueueMotorCommand(MotorAction::TurnRight, clamped_ms);
        } else if (action == "wiggle") {
            return QueueMotorCommand(MotorAction::Wiggle, clamped_ms);
        } else if (action == "turn_around") {
            return QueueMotorCommand(MotorAction::TurnAround, clamped_ms);
        }
        return false;
    }

    virtual bool ControlLight(bool on) override {
        return SetLightState(on, light_blink_ms_.load(std::memory_order_relaxed));
    }

    bool IsLightOn() const override {
        return light_on_.load(std::memory_order_relaxed);
    }

    int GetLightBlinkMs() const override {
        return light_blink_ms_.load(std::memory_order_relaxed);
    }

    void ReloadRemoteMqtt() override {
        if (remote_mqtt_) {
            remote_mqtt_->Reload();
        }
    }

    std::string GetRemoteMqttStatusJson() const override {
        if (remote_mqtt_) {
            return remote_mqtt_->GetStatusJson();
        }
        return "{\"supported\":false}";
    }
};

DECLARE_BOARD(CompactWifiBoard);
