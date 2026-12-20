#include "remote_mqtt_client.h"

#include "application.h"
#include "assets/lang_config.h"
#include "audio_codec.h"
#include "board.h"
#include "cjson_utils.h"
#include "display.h"
#include "settings.h"
#include "ssid_manager.h"
#include "wifi_manager.h"

#include <esp_crt_bundle.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {
constexpr const char* TAG = "RemoteMqtt";
constexpr const char* kNvsNamespace = "remote_mqtt";
constexpr const char* kDefaultHost = "broker.emqx.io";
constexpr int kDefaultPort = 1883;
constexpr size_t kMaxRxPayloadBytes = 8192;
constexpr uint64_t kTelemetryIntervalUs = 10ULL * 1000ULL * 1000ULL;
constexpr uint64_t kRebootDelayUs = 250ULL * 1000ULL;

const char* DeviceStateToCode(DeviceState state) {
    switch (state) {
        case kDeviceStateIdle:
            return "idle";
        case kDeviceStateListening:
            return "listening";
        case kDeviceStateSpeaking:
            return "speaking";
        case kDeviceStateNotifying:
            return "notifying";
        case kDeviceStateStarting:
            return "starting";
        case kDeviceStateWifiConfiguring:
            return "wifi_configuring";
        case kDeviceStateConnecting:
            return "connecting";
        case kDeviceStateActivating:
            return "activating";
        case kDeviceStateUpgrading:
            return "upgrading";
        case kDeviceStateAudioTesting:
            return "audio_testing";
        case kDeviceStateFatalError:
            return "fatal_error";
        default:
            return "unknown";
    }
}

const char* DeviceStateToVietnamese(DeviceState state) {
    switch (state) {
        case kDeviceStateIdle:
            return "Sẵn sàng (Nghỉ)";
        case kDeviceStateListening:
            return "Đang nghe...";
        case kDeviceStateSpeaking:
            return "Đang nói...";
        case kDeviceStateNotifying:
            return "Đang phát thông báo/nhạc";
        case kDeviceStateStarting:
            return "Khởi động";
        case kDeviceStateWifiConfiguring:
            return "Cấu hình WiFi";
        case kDeviceStateConnecting:
            return "Đang kết nối...";
        case kDeviceStateActivating:
            return "Đang kích hoạt...";
        case kDeviceStateUpgrading:
            return "Đang cập nhật...";
        case kDeviceStateFatalError:
            return "Lỗi hệ thống";
        default:
            return "Bận...";
    }
}

std::string BuildAckJson(const std::string& req_id, const std::string& cmd, bool ok,
                         const std::string& message, const std::string& data_json) {
    CJsonUniquePtr root(cJSON_CreateObject());
    if (root == nullptr) {
        return "{\"status\":\"error\",\"message\":\"OOM\"}";
    }
    if (!req_id.empty()) {
        cJSON_AddStringToObject(root.get(), "id", req_id.c_str());
    }
    if (!cmd.empty()) {
        cJSON_AddStringToObject(root.get(), "cmd", cmd.c_str());
    }
    cJSON_AddStringToObject(root.get(), "status", ok ? "ok" : "error");
    if (!message.empty()) {
        cJSON_AddStringToObject(root.get(), "message", message.c_str());
    }
    if (!data_json.empty()) {
        cJSON* data = cJSON_Parse(data_json.c_str());
        if (data != nullptr) {
            cJSON_AddItemToObject(root.get(), "data", data);
        } else {
            cJSON_AddStringToObject(root.get(), "data", data_json.c_str());
        }
    }
    CJsonStringUniquePtr printed(cJSON_PrintUnformatted(root.get()));
    return printed != nullptr ? std::string(printed.get()) : std::string("{}");
}

std::string ExtractRequestId(cJSON* root) {
    cJSON* id_item = cJSON_GetObjectItem(root, "id");
    if (cJSON_IsString(id_item) && id_item->valuestring != nullptr) {
        return id_item->valuestring;
    }
    if (cJSON_IsNumber(id_item)) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.0f", id_item->valuedouble);
        return buf;
    }
    return {};
}

bool ConstantTimeEquals(const std::string& a, const std::string& b) {
    const size_t max_len = a.size() > b.size() ? a.size() : b.size();
    unsigned char diff = static_cast<unsigned char>(a.size() ^ b.size());
    for (size_t i = 0; i < max_len; ++i) {
        unsigned char ca = i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
        unsigned char cb = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        diff |= static_cast<unsigned char>(ca ^ cb);
    }
    return diff == 0;
}
}  // namespace

RemoteMqttClient::RemoteMqttClient(RemoteMqttCallbacks callbacks)
    : callbacks_(std::move(callbacks)) {
    esp_timer_create_args_t telemetry_args = {
        .callback = &RemoteMqttClient::TelemetryTimerCallback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "remote_mqtt_telem",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&telemetry_args, &telemetry_timer_));

    esp_timer_create_args_t reboot_args = {
        .callback = &RemoteMqttClient::RebootTimerCallback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "remote_mqtt_reboot",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&reboot_args, &reboot_timer_));
}

RemoteMqttClient::~RemoteMqttClient() {
    {
        std::lock_guard<std::recursive_mutex> lock(lifecycle_mutex_);
        StopLocked();
    }
    if (telemetry_timer_ != nullptr) {
        esp_timer_delete(telemetry_timer_);
        telemetry_timer_ = nullptr;
    }
    if (reboot_timer_ != nullptr) {
        esp_timer_delete(reboot_timer_);
        reboot_timer_ = nullptr;
    }
}

std::string RemoteMqttClient::GetMacHex6() {
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char buf[7];
    snprintf(buf, sizeof(buf), "%02x%02x%02x", mac[3], mac[4], mac[5]);
    return std::string(buf);
}

std::string RemoteMqttClient::TrimSlashes(const std::string& value) {
    size_t start = 0;
    while (start < value.size() && (value[start] == '/' || value[start] == ' ')) {
        ++start;
    }
    size_t end = value.size();
    while (end > start && (value[end - 1] == '/' || value[end - 1] == ' ')) {
        --end;
    }
    return value.substr(start, end - start);
}

std::string RemoteMqttClient::GetDefaultPrefix() { return "xiaozhi/" + GetMacHex6(); }

RemoteMqttConfig RemoteMqttClient::LoadConfig() {
    Settings settings(kNvsNamespace, false);
    RemoteMqttConfig cfg;
    cfg.enabled = settings.GetBool("enabled", true);
    cfg.host = settings.GetString("host", kDefaultHost);
    cfg.port = settings.GetInt("port", kDefaultPort);
    if (cfg.port <= 0 || cfg.port > 65535) {
        cfg.port = kDefaultPort;
    }
    cfg.use_tls = settings.GetBool("use_tls", cfg.port == 8883);
    cfg.username = settings.GetString("username", "");
    cfg.password = settings.GetString("password", "");
    cfg.prefix = TrimSlashes(settings.GetString("prefix", ""));
    if (cfg.prefix.empty()) {
        cfg.prefix = GetDefaultPrefix();
    }
    cfg.client_id = settings.GetString("client_id", "");
    if (cfg.client_id.empty()) {
        cfg.client_id = "xiaozhi-esp32-" + GetMacHex6();
    }
    cfg.auth_token = settings.GetString("auth_token", "");
    return cfg;
}

void RemoteMqttClient::OnNetworkConnected() {
    std::lock_guard<std::recursive_mutex> lock(lifecycle_mutex_);
    network_connected_ = true;
    StartLocked();
}

void RemoteMqttClient::OnNetworkDisconnected() {
    std::lock_guard<std::recursive_mutex> lock(lifecycle_mutex_);
    network_connected_ = false;
    StopLocked();
}

void RemoteMqttClient::Reload() {
    std::lock_guard<std::recursive_mutex> lock(lifecycle_mutex_);
    StopLocked();
    if (network_connected_) {
        StartLocked();
    }
}

void RemoteMqttClient::StartLocked() {
    if (client_ != nullptr) {
        return;
    }

    RemoteMqttConfig cfg = LoadConfig();
    {
        std::lock_guard<std::mutex> state_lock(state_mutex_);
        config_ = cfg;
        cmd_topic_ = config_.prefix + "/cmd";
        status_topic_ = config_.prefix + "/status";
        state_topic_ = config_.prefix + "/state";
        ack_topic_ = config_.prefix + "/ack";
        connected_ = false;
        last_error_.clear();
    }

    if (!cfg.enabled) {
        ESP_LOGI(TAG, "Remote MQTT is disabled in NVS");
        return;
    }

    if (cfg.host.empty()) {
        std::lock_guard<std::mutex> state_lock(state_mutex_);
        last_error_ = "MQTT host is empty";
        ESP_LOGW(TAG, "Remote MQTT host is empty");
        return;
    }

    esp_mqtt_client_config_t mqtt_cfg = {};
    mqtt_cfg.broker.address.hostname = cfg.host.c_str();
    mqtt_cfg.broker.address.port = static_cast<uint32_t>(cfg.port);
    if (cfg.use_tls || cfg.port == 8883) {
        mqtt_cfg.broker.address.transport = MQTT_TRANSPORT_OVER_SSL;
        mqtt_cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    } else {
        mqtt_cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
    }

    mqtt_cfg.credentials.client_id = cfg.client_id.c_str();
    if (!cfg.username.empty()) {
        mqtt_cfg.credentials.username = cfg.username.c_str();
    }
    if (!cfg.password.empty()) {
        mqtt_cfg.credentials.authentication.password = cfg.password.c_str();
    }

    mqtt_cfg.session.keepalive = 60;
    mqtt_cfg.session.last_will.topic = status_topic_.c_str();
    mqtt_cfg.session.last_will.msg = "offline";
    mqtt_cfg.session.last_will.msg_len = 7;
    mqtt_cfg.session.last_will.qos = 1;
    mqtt_cfg.session.last_will.retain = 1;

    mqtt_cfg.network.reconnect_timeout_ms = 5000;
    mqtt_cfg.task.stack_size = 6144;
    mqtt_cfg.buffer.size = 2048;
    mqtt_cfg.buffer.out_size = 2048;

    client_ = esp_mqtt_client_init(&mqtt_cfg);
    if (client_ == nullptr) {
        std::lock_guard<std::mutex> state_lock(state_mutex_);
        last_error_ = "Failed to initialize MQTT client";
        ESP_LOGE(TAG, "Failed to init remote MQTT client");
        return;
    }

    esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, &RemoteMqttClient::MqttEventHandler,
                                   this);
    esp_err_t err = esp_mqtt_client_start(client_);
    if (err != ESP_OK) {
        std::lock_guard<std::mutex> state_lock(state_mutex_);
        last_error_ = esp_err_to_name(err);
        ESP_LOGE(TAG, "Failed to start remote MQTT client: %s", esp_err_to_name(err));
        esp_mqtt_client_destroy(client_);
        client_ = nullptr;
        return;
    }

    const bool use_tls = (cfg.use_tls || cfg.port == 8883);
    if (!use_tls) {
        ESP_LOGW(TAG, "SECURITY WARNING: Remote MQTT is running WITHOUT TLS (%s:%d)",
                 cfg.host.c_str(), cfg.port);
    }
    if (cfg.username.empty() && cfg.auth_token.empty()) {
        ESP_LOGW(TAG,
                 "SECURITY WARNING: Remote MQTT has no username and no auth_token; "
                 "anyone knowing prefix '%s' can send commands",
                 cfg.prefix.c_str());
    }
    ESP_LOGI(TAG, "Remote MQTT started (%s://%s:%d, prefix=%s)", use_tls ? "mqtts" : "mqtt",
             cfg.host.c_str(), cfg.port, cfg.prefix.c_str());
}

void RemoteMqttClient::StopLocked() {
    if (telemetry_timer_ != nullptr) {
        esp_timer_stop(telemetry_timer_);
    }

    esp_mqtt_client_handle_t handle = client_;
    client_ = nullptr;
    if (handle != nullptr) {
        if (IsConnected()) {
            esp_mqtt_client_publish(handle, status_topic_.c_str(), "offline", 7, 1, 1);
        }
        esp_mqtt_client_stop(handle);
        esp_mqtt_client_destroy(handle);
    }

    std::lock_guard<std::mutex> state_lock(state_mutex_);
    connected_ = false;
    rx_topic_.clear();
    rx_payload_.clear();
}

bool RemoteMqttClient::IsConnected() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return connected_;
}

std::string RemoteMqttClient::GetStatusJson() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    RemoteMqttConfig cfg =
        (config_.host.empty() && config_.prefix.empty()) ? LoadConfig() : config_;
    std::string cmd_topic = cmd_topic_.empty() ? (cfg.prefix + "/cmd") : cmd_topic_;
    std::string state_topic = state_topic_.empty() ? (cfg.prefix + "/state") : state_topic_;
    std::string ack_topic = ack_topic_.empty() ? (cfg.prefix + "/ack") : ack_topic_;
    std::string status_topic = status_topic_.empty() ? (cfg.prefix + "/status") : status_topic_;

    CJsonUniquePtr root(cJSON_CreateObject());
    if (root == nullptr) {
        return "{}";
    }
    cJSON_AddBoolToObject(root.get(), "supported", true);
    cJSON_AddBoolToObject(root.get(), "enabled", cfg.enabled);
    cJSON_AddBoolToObject(root.get(), "connected", connected_);
    cJSON_AddStringToObject(root.get(), "host", cfg.host.c_str());
    cJSON_AddNumberToObject(root.get(), "port", cfg.port);
    cJSON_AddBoolToObject(root.get(), "use_tls", cfg.use_tls || cfg.port == 8883);
    cJSON_AddStringToObject(root.get(), "username", cfg.username.c_str());
    cJSON_AddBoolToObject(root.get(), "has_password", !cfg.password.empty());
    cJSON_AddBoolToObject(root.get(), "has_auth_token", !cfg.auth_token.empty());
    cJSON_AddStringToObject(root.get(), "prefix", cfg.prefix.c_str());
    cJSON_AddStringToObject(root.get(), "client_id", cfg.client_id.c_str());
    cJSON_AddStringToObject(root.get(), "cmd_topic", cmd_topic.c_str());
    cJSON_AddStringToObject(root.get(), "state_topic", state_topic.c_str());
    cJSON_AddStringToObject(root.get(), "ack_topic", ack_topic.c_str());
    cJSON_AddStringToObject(root.get(), "status_topic", status_topic.c_str());
    cJSON_AddStringToObject(root.get(), "last_error", last_error_.c_str());

    CJsonStringUniquePtr printed(cJSON_PrintUnformatted(root.get()));
    return printed != nullptr ? std::string(printed.get()) : std::string("{}");
}

void RemoteMqttClient::MqttEventHandler(void* handler_args, esp_event_base_t base, int32_t event_id,
                                        void* event_data) {
    (void)base;
    (void)event_id;
    auto* self = static_cast<RemoteMqttClient*>(handler_args);
    auto* event = static_cast<esp_mqtt_event_handle_t>(event_data);
    if (self != nullptr && event != nullptr) {
        self->HandleEvent(event);
    }
}

void RemoteMqttClient::HandleEvent(esp_mqtt_event_handle_t event) {
    switch (event->event_id) {
        case MQTT_EVENT_CONNECTED: {
            std::string cmd_topic;
            std::string status_topic;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                connected_ = true;
                last_error_.clear();
                cmd_topic = cmd_topic_;
                status_topic = status_topic_;
            }
            ESP_LOGI(TAG, "Connected to broker, subscribing to %s", cmd_topic.c_str());
            esp_mqtt_client_subscribe_single(event->client, cmd_topic.c_str(), 1);
            std::string vision_response_topic;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                vision_response_topic = config_.prefix + "/vision/response";
            }
            esp_mqtt_client_subscribe_single(event->client, vision_response_topic.c_str(), 1);
            esp_mqtt_client_publish(event->client, status_topic.c_str(), "online", 6, 1, 1);

            if (telemetry_timer_ != nullptr) {
                esp_timer_stop(telemetry_timer_);
                esp_timer_start_periodic(telemetry_timer_, kTelemetryIntervalUs);
            }
            Application::GetInstance().Schedule([this]() { PublishStateAsync(); });
            break;
        }
        case MQTT_EVENT_DISCONNECTED: {
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                connected_ = false;
            }
            if (telemetry_timer_ != nullptr) {
                esp_timer_stop(telemetry_timer_);
            }
            ESP_LOGW(TAG, "Disconnected from broker");
            break;
        }
        case MQTT_EVENT_DATA: {
            if (event->current_data_offset == 0) {
                rx_topic_.assign(event->topic != nullptr ? event->topic : "", event->topic_len);
                rx_payload_.clear();
                if (event->total_data_len > 0 &&
                    static_cast<size_t>(event->total_data_len) <= kMaxRxPayloadBytes) {
                    rx_payload_.reserve(static_cast<size_t>(event->total_data_len));
                }
            }
            if (event->total_data_len < 0 ||
                static_cast<size_t>(event->total_data_len) > kMaxRxPayloadBytes) {
                rx_topic_.clear();
                rx_payload_.clear();
                ESP_LOGW(TAG, "Dropping oversized MQTT payload (%d bytes)", event->total_data_len);
                break;
            }
            if (event->data != nullptr && event->data_len > 0) {
                if (rx_payload_.size() + static_cast<size_t>(event->data_len) <=
                    kMaxRxPayloadBytes) {
                    rx_payload_.append(event->data, static_cast<size_t>(event->data_len));
                }
            }
            if (event->current_data_offset + event->data_len >= event->total_data_len) {
                std::string topic = std::move(rx_topic_);
                std::string payload = std::move(rx_payload_);
                rx_topic_.clear();
                rx_payload_.clear();
                std::string cmd_topic;
                std::string vision_response_topic;
                {
                    std::lock_guard<std::mutex> lock(state_mutex_);
                    cmd_topic = cmd_topic_;
                    vision_response_topic = config_.prefix + "/vision/response";
                }
                if (topic == vision_response_topic) {
                    CJsonUniquePtr response(cJSON_Parse(payload.c_str()));
                    cJSON* id = response ? cJSON_GetObjectItem(response.get(), "id") : nullptr;
                    if (cJSON_IsString(id)) {
                        std::lock_guard<std::mutex> lock(vision_mutex_);
                        if (std::string(id->valuestring) == vision_response_id_) {
                            vision_response_ = payload;
                            vision_response_ready_ = true;
                            vision_cv_.notify_one();
                        }
                    }
                } else if (topic == cmd_topic) {
                    HandleCommandMessage(event->client, topic, payload);
                } else {
                    ESP_LOGW(TAG, "Ignoring unexpected MQTT topic: %s", topic.c_str());
                }
            }
            break;
        }
        case MQTT_EVENT_ERROR: {
            std::string err_msg = "MQTT error";
            if (event->error_handle != nullptr) {
                if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
                    err_msg = "Connection refused (" +
                              std::to_string(event->error_handle->connect_return_code) + ")";
                } else if (event->error_handle->esp_tls_last_esp_err != ESP_OK) {
                    err_msg = esp_err_to_name(event->error_handle->esp_tls_last_esp_err);
                } else if (event->error_handle->esp_transport_sock_errno != 0) {
                    err_msg = "Socket errno " +
                              std::to_string(event->error_handle->esp_transport_sock_errno);
                }
            }
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                last_error_ = err_msg;
            }
            ESP_LOGW(TAG, "MQTT error: %s", err_msg.c_str());
            break;
        }
        default:
            break;
    }
}

std::string RemoteMqttClient::BuildStateJson() const {
    auto& app = Application::GetInstance();
    auto& board = Board::GetInstance();
    auto* codec = board.GetAudioCodec();

    int battery_level = -1;
    bool charging = false;
    bool discharging = false;
    board.GetBatteryLevel(battery_level, charging, discharging);

    esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip_info = {};
    char ip_str[16] = "0.0.0.0";
    if (netif != nullptr && esp_netif_get_ip_info(netif, &ip_info) == ESP_OK) {
        snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ip_info.ip));
    }

    DeviceState state = app.GetDeviceState();
    bool animated = callbacks_.is_animated_mode ? callbacks_.is_animated_mode() : false;
    bool light_on = callbacks_.is_light_on ? callbacks_.is_light_on() : board.IsLightOn();
    int light_blink_ms =
        callbacks_.get_light_blink_ms ? callbacks_.get_light_blink_ms() : board.GetLightBlinkMs();
    std::string wifi_ssid = WifiManager::GetInstance().GetSsid();
    bool auth_required = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        auth_required = !config_.auth_token.empty();
    }

    CJsonUniquePtr root(cJSON_CreateObject());
    if (root == nullptr) {
        return "{}";
    }
    cJSON_AddBoolToObject(root.get(), "online", true);
    cJSON_AddStringToObject(root.get(), "state", DeviceStateToCode(state));
    cJSON_AddStringToObject(root.get(), "state_vi", DeviceStateToVietnamese(state));
    cJSON_AddNumberToObject(root.get(), "volume", codec != nullptr ? codec->output_volume() : 0);
    cJSON_AddNumberToObject(root.get(), "battery", battery_level);
    cJSON_AddBoolToObject(root.get(), "charging", charging);
    cJSON_AddBoolToObject(root.get(), "discharging", discharging);
    cJSON_AddNumberToObject(root.get(), "free_ram", static_cast<double>(esp_get_free_heap_size()));
    cJSON_AddNumberToObject(root.get(), "uptime",
                            static_cast<double>(esp_timer_get_time() / 1000000ULL));
    cJSON_AddStringToObject(root.get(), "ip", ip_str);
    cJSON_AddStringToObject(root.get(), "display_mode", animated ? "animated" : "default");
    cJSON_AddBoolToObject(root.get(), "light_on", light_on);
    cJSON_AddNumberToObject(root.get(), "light_blink_ms", light_blink_ms);
    cJSON_AddStringToObject(root.get(), "wifi_ssid", wifi_ssid.c_str());
    cJSON_AddBoolToObject(root.get(), "auth_required", auth_required);

    CJsonStringUniquePtr printed(cJSON_PrintUnformatted(root.get()));
    return printed != nullptr ? std::string(printed.get()) : std::string("{}");
}

bool RemoteMqttClient::PublishRaw(const std::string& topic, const std::string& payload, int qos,
                                  int retain) {
    std::lock_guard<std::recursive_mutex> lock(lifecycle_mutex_);
    if (client_ == nullptr || !IsConnected()) {
        return false;
    }
    int msg_id = esp_mqtt_client_publish(client_, topic.c_str(), payload.data(),
                                         static_cast<int>(payload.size()), qos, retain);
    return msg_id >= 0;
}

std::expected<std::string, std::string> RemoteMqttClient::DetectObjects(
    const std::string& question) {
    const std::string request_id = std::to_string(esp_timer_get_time());
    std::string request_topic;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!connected_ || client_ == nullptr) {
            return std::unexpected("Remote MQTT is disconnected");
        }
        request_topic = config_.prefix + "/vision/request";
    }

    CJsonUniquePtr request(cJSON_CreateObject());
    if (request == nullptr) {
        return std::unexpected("Failed to create vision request");
    }
    cJSON_AddStringToObject(request.get(), "id", request_id.c_str());
    cJSON_AddStringToObject(request.get(), "question", question.c_str());
    CJsonStringUniquePtr request_json(cJSON_PrintUnformatted(request.get()));
    if (request_json == nullptr) {
        return std::unexpected("Failed to serialize vision request");
    }

    std::unique_lock<std::mutex> lock(vision_mutex_);
    vision_response_id_ = request_id;
    vision_response_.clear();
    vision_response_ready_ = false;
    if (!PublishRaw(request_topic, request_json.get(), 0, 0)) {
        vision_response_id_.clear();
        return std::unexpected("Failed to publish webcam capture request");
    }
    if (!vision_cv_.wait_for(lock, std::chrono::seconds(45),
                             [this]() { return vision_response_ready_; })) {
        vision_response_id_.clear();
        return std::unexpected("Timed out waiting for the webcam/API response");
    }
    std::string payload = std::move(vision_response_);
    vision_response_id_.clear();
    vision_response_ready_ = false;
    lock.unlock();

    CJsonUniquePtr response(cJSON_Parse(payload.c_str()));
    cJSON* status = response ? cJSON_GetObjectItem(response.get(), "status") : nullptr;
    if (!cJSON_IsString(status) || strcmp(status->valuestring, "ok") != 0) {
        cJSON* error = response ? cJSON_GetObjectItem(response.get(), "error") : nullptr;
        return std::unexpected(cJSON_IsString(error) ? error->valuestring
                                                     : "Webcam detection failed");
    }
    cJSON* result = cJSON_GetObjectItem(response.get(), "result");
    cJSON* objects = cJSON_IsObject(result) ? cJSON_GetObjectItem(result, "objects") : nullptr;
    cJSON* description =
        cJSON_IsObject(result) ? cJSON_GetObjectItem(result, "description") : nullptr;
    if (cJSON_IsString(description) && description->valuestring != nullptr &&
        description->valuestring[0] != '\0') {
        return std::string(description->valuestring);
    }
    if (cJSON_IsArray(objects)) {
        CJsonStringUniquePtr objects_json(cJSON_PrintUnformatted(objects));
        return objects_json != nullptr ? std::string(objects_json.get()) : std::string("[]");
    }
    return std::unexpected("Detection response is missing result.description or result.objects");
}

void RemoteMqttClient::PublishAckDirect(esp_mqtt_client_handle_t client, const std::string& topic,
                                        const std::string& req_id, const std::string& cmd, bool ok,
                                        const std::string& message, const std::string& data_json) {
    if (client == nullptr || topic.empty()) {
        return;
    }
    std::string payload = BuildAckJson(req_id, cmd, ok, message, data_json);
    esp_mqtt_client_publish(client, topic.c_str(), payload.data(), static_cast<int>(payload.size()),
                            0, 0);
}

void RemoteMqttClient::PublishAckAsync(const std::string& req_id, const std::string& cmd, bool ok,
                                       const std::string& message, const std::string& data_json) {
    std::string topic;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        topic = ack_topic_;
    }
    if (topic.empty()) {
        return;
    }
    PublishRaw(topic, BuildAckJson(req_id, cmd, ok, message, data_json), 0, 0);
}

void RemoteMqttClient::PublishStateAsync() {
    std::string topic;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!connected_) {
            return;
        }
        topic = state_topic_;
    }
    if (!topic.empty()) {
        PublishRaw(topic, BuildStateJson(), 0, 0);
    }
}

void RemoteMqttClient::TelemetryTimerCallback(void* arg) {
    auto* self = static_cast<RemoteMqttClient*>(arg);
    if (self != nullptr && self->IsConnected()) {
        Application::GetInstance().Schedule([self]() { self->PublishStateAsync(); });
    }
}

void RemoteMqttClient::RebootTimerCallback(void* arg) {
    (void)arg;
    Application::GetInstance().Schedule([]() { Application::GetInstance().Reboot(); });
}

void RemoteMqttClient::HandleCommandMessage(esp_mqtt_client_handle_t client,
                                            const std::string& topic, const std::string& payload) {
    (void)topic;
    std::string ack_topic;
    std::string state_topic;
    std::string required_token;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        ack_topic = ack_topic_;
        state_topic = state_topic_;
        required_token = config_.auth_token;
    }

    CJsonUniquePtr root(cJSON_Parse(payload.c_str()));
    if (root == nullptr || !cJSON_IsObject(root.get())) {
        PublishAckDirect(client, ack_topic, "", "", false, "Invalid JSON payload");
        return;
    }

    std::string req_id = ExtractRequestId(root.get());
    std::string cmd;
    cJSON* cmd_item = cJSON_GetObjectItem(root.get(), "cmd");
    if (cJSON_IsString(cmd_item) && cmd_item->valuestring != nullptr) {
        cmd = cmd_item->valuestring;
    } else if (cJSON_IsString(cJSON_GetObjectItem(root.get(), "action"))) {
        cmd = "chassis";
    }

    if (cmd.empty()) {
        PublishAckDirect(client, ack_topic, req_id, "", false, "Missing cmd field");
        return;
    }

    if (!required_token.empty()) {
        cJSON* token_item = cJSON_GetObjectItem(root.get(), "token");
        if (!cJSON_IsString(token_item) || token_item->valuestring == nullptr ||
            !ConstantTimeEquals(required_token, token_item->valuestring)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Unauthorized: invalid token");
            return;
        }
    }

    if (cmd == "ping" || cmd == "get_state" || cmd == "get_info" || cmd == "state") {
        Application::GetInstance().Schedule([this, req_id, cmd]() {
            std::string state_json = BuildStateJson();
            std::string topic_copy;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                topic_copy = state_topic_;
            }
            if (!topic_copy.empty()) {
                PublishRaw(topic_copy, state_json, 0, 0);
            }
            PublishAckAsync(req_id, cmd, true, "", state_json);
        });
        return;
    }

    if (cmd == "move") {
        cJSON* x_item = cJSON_GetObjectItem(root.get(), "x");
        cJSON* y_item = cJSON_GetObjectItem(root.get(), "y");
        cJSON* dur_item = cJSON_GetObjectItem(root.get(), "duration_ms");
        int x = cJSON_IsNumber(x_item) ? x_item->valueint : 0;
        int y = cJSON_IsNumber(y_item) ? y_item->valueint : 0;
        int duration_ms = cJSON_IsNumber(dur_item) ? dur_item->valueint : 300;

        const char* action = "stop";
        int abs_x = x < 0 ? -x : x;
        int abs_y = y < 0 ? -y : y;
        if (abs_x >= 15 || abs_y >= 15) {
            if (abs_y >= abs_x) {
                action = (y > 0) ? "forward" : "backward";
            } else {
                action = (x < 0) ? "left" : "right";
            }
        }
        bool ok = callbacks_.on_chassis &&
                  callbacks_.on_chassis(action, std::strcmp(action, "stop") == 0 ? 0 : duration_ms);
        PublishAckDirect(client, ack_topic, req_id, cmd, ok,
                         ok ? std::string("Chassis: ") + action : "Chassis unsupported");
        return;
    }

    if (cmd == "chassis" || cmd == "forward" || cmd == "backward" || cmd == "left" ||
        cmd == "right" || cmd == "wiggle" || cmd == "turn_around" || cmd == "stop") {
        std::string action = cmd;
        if (cmd == "chassis") {
            cJSON* action_item = cJSON_GetObjectItem(root.get(), "action");
            if (!cJSON_IsString(action_item) || action_item->valuestring == nullptr) {
                PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing action field");
                return;
            }
            action = action_item->valuestring;
        }
        cJSON* dur_item = cJSON_GetObjectItem(root.get(), "duration_ms");
        int default_dur = (action == "stop") ? 0 : 1000;
        int duration_ms = cJSON_IsNumber(dur_item) ? dur_item->valueint : default_dur;
        bool ok = callbacks_.on_chassis && callbacks_.on_chassis(action, duration_ms);
        PublishAckDirect(client, ack_topic, req_id, cmd, ok,
                         ok ? std::string("Chassis: ") + action : "Invalid or unsupported action");
        return;
    }

    if (cmd == "light") {
        cJSON* on_item = cJSON_GetObjectItem(root.get(), "on");
        if (!cJSON_IsBool(on_item)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing boolean on field");
            return;
        }
        bool on = cJSON_IsTrue(on_item);
        cJSON* blink_item = cJSON_GetObjectItem(root.get(), "blink_ms");
        int blink_ms = cJSON_IsNumber(blink_item) ? blink_item->valueint : 0;
        if (blink_ms != 0) {
            if (blink_ms < 100)
                blink_ms = 100;
            if (blink_ms > 5000)
                blink_ms = 5000;
        }
        bool ok = callbacks_.on_light && callbacks_.on_light(on, blink_ms);
        Application::GetInstance().Schedule([this]() { PublishStateAsync(); });
        PublishAckDirect(client, ack_topic, req_id, cmd, ok,
                         on ? "Light ON (blinking)" : "Light OFF");
        return;
    }

    if (cmd == "horn") {
        Application::GetInstance().Schedule(
            []() { Application::GetInstance().PlaySound(Lang::Sounds::OGG_EXCLAMATION); });
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Horn played");
        return;
    }

    if (cmd == "volume") {
        cJSON* vol_item = cJSON_GetObjectItem(root.get(), "volume");
        if (!cJSON_IsNumber(vol_item)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing numeric volume field");
            return;
        }
        int vol = vol_item->valueint;
        if (vol < 0)
            vol = 0;
        if (vol > 100)
            vol = 100;
        Application::GetInstance().Schedule([this, req_id, cmd, vol]() {
            auto* codec = Board::GetInstance().GetAudioCodec();
            if (codec != nullptr) {
                codec->SetOutputVolume(vol);
            }
            PublishStateAsync();
            PublishAckAsync(req_id, cmd, codec != nullptr, "Volume set to " + std::to_string(vol));
        });
        return;
    }

    if (cmd == "chat_toggle" || cmd == "wake") {
        Application::GetInstance().ToggleChatState();
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Toggled chat state");
        return;
    }

    if (cmd == "chat_text") {
        cJSON* text_item = cJSON_GetObjectItem(root.get(), "text");
        if (!cJSON_IsString(text_item) || text_item->valuestring == nullptr ||
            text_item->valuestring[0] == '\0') {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing non-empty text field");
            return;
        }
        std::string text(text_item->valuestring);
        if (text.size() > 512) {
            text.resize(512);
        }
        Application::GetInstance().ChatText(text);
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Chat text sent");
        return;
    }

    if (cmd == "chat_history") {
        Application::GetInstance().Schedule([this, req_id, cmd]() {
            const auto& history = Application::GetInstance().GetChatHistory();
            CJsonUniquePtr arr(cJSON_CreateArray());
            if (arr != nullptr) {
                for (const auto& msg : history) {
                    cJSON* obj = cJSON_CreateObject();
                    if (obj != nullptr) {
                        cJSON_AddStringToObject(obj, "role", msg.first.c_str());
                        cJSON_AddStringToObject(obj, "content", msg.second.c_str());
                        cJSON_AddItemToArray(arr.get(), obj);
                    }
                }
            }
            CJsonStringUniquePtr printed(arr != nullptr ? cJSON_PrintUnformatted(arr.get())
                                                        : nullptr);
            PublishAckAsync(req_id, cmd, true, "",
                            printed != nullptr ? std::string(printed.get()) : "[]");
        });
        return;
    }

    if (cmd == "play" || cmd == "play_audio") {
        cJSON* url_item = cJSON_GetObjectItem(root.get(), "url");
        if (!cJSON_IsString(url_item) || url_item->valuestring == nullptr ||
            std::strlen(url_item->valuestring) > 512 ||
            (std::strncmp(url_item->valuestring, "http://", 7) != 0 &&
             std::strncmp(url_item->valuestring, "https://", 8) != 0)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false,
                             "Invalid or missing http(s) url");
            return;
        }
        std::string url = url_item->valuestring;
        Application::GetInstance().Schedule(
            [url = std::move(url)]() { Application::GetInstance().StartNotification(url, {}); });
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Playing audio URL");
        return;
    }

    if (cmd == "stop_audio") {
        Application::GetInstance().Schedule(
            []() { Application::GetInstance().StopNotification(); });
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Stopped audio");
        return;
    }

    if (cmd == "emotion") {
        cJSON* em_item = cJSON_GetObjectItem(root.get(), "emotion");
        if (!cJSON_IsString(em_item) || em_item->valuestring == nullptr ||
            em_item->valuestring[0] == '\0') {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing emotion field");
            return;
        }
        std::string emotion = em_item->valuestring;
        Application::GetInstance().Schedule([em = std::move(emotion)]() {
            auto* display = Board::GetInstance().GetDisplay();
            if (display != nullptr) {
                display->SetEmotion(em.c_str());
            }
        });
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Emotion updated");
        return;
    }

    if (cmd == "display_mode") {
        cJSON* mode_item = cJSON_GetObjectItem(root.get(), "mode");
        if (!cJSON_IsString(mode_item) || mode_item->valuestring == nullptr) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing mode field");
            return;
        }
        std::string mode = mode_item->valuestring;
        cJSON* interval_item = cJSON_GetObjectItem(root.get(), "interval_ms");
        int interval_ms = cJSON_IsNumber(interval_item) ? interval_item->valueint : 4000;
        if (interval_ms < 500)
            interval_ms = 500;
        if (interval_ms > 30000)
            interval_ms = 30000;

        Application::GetInstance().Schedule([this, req_id, cmd, mode, interval_ms]() {
            bool ok = callbacks_.on_display_mode && callbacks_.on_display_mode(mode, interval_ms);
            if (ok) {
                PublishStateAsync();
            }
            PublishAckAsync(
                req_id, cmd, ok,
                ok ? ("Display mode: " + mode) : "Invalid mode; use default or animated");
        });
        return;
    }

    if (cmd == "schedule_list") {
        std::string items_json = callbacks_.on_schedule_list ? callbacks_.on_schedule_list() : "[]";
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "", items_json);
        return;
    }

    if (cmd == "schedule_add") {
        cJSON* title_item = cJSON_GetObjectItem(root.get(), "title");
        cJSON* time_item = cJSON_GetObjectItem(root.get(), "time");
        cJSON* repeat_item = cJSON_GetObjectItem(root.get(), "repeat");
        if (!cJSON_IsString(title_item) || !cJSON_IsString(time_item)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing title or time");
            return;
        }
        std::string repeat = (cJSON_IsString(repeat_item) && repeat_item->valuestring != nullptr)
                                 ? repeat_item->valuestring
                                 : "once";
        bool ok = false;
        std::string msg = callbacks_.on_schedule_add
                              ? callbacks_.on_schedule_add(title_item->valuestring,
                                                           time_item->valuestring, repeat, ok)
                              : "Schedule not supported";
        PublishAckDirect(client, ack_topic, req_id, cmd, ok, msg);
        return;
    }

    if (cmd == "schedule_delete") {
        cJSON* id_item = cJSON_GetObjectItem(root.get(), "schedule_id");
        if (!cJSON_IsNumber(id_item)) {
            id_item = cJSON_GetObjectItem(root.get(), "sched_id");
        }
        if (!cJSON_IsNumber(id_item)) {
            id_item = cJSON_GetObjectItem(root.get(), "target_id");
        }
        if (!cJSON_IsNumber(id_item)) {
            id_item = cJSON_GetObjectItem(root.get(), "id");
        }
        if (!cJSON_IsNumber(id_item)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing numeric schedule_id");
            return;
        }
        bool ok = false;
        std::string msg = callbacks_.on_schedule_delete
                              ? callbacks_.on_schedule_delete(id_item->valueint, ok)
                              : "Schedule not supported";
        PublishAckDirect(client, ack_topic, req_id, cmd, ok, msg);
        return;
    }

    if (cmd == "schedule_set") {
        cJSON* items_item = cJSON_GetObjectItem(root.get(), "items");
        if (!cJSON_IsArray(items_item)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing items array");
            return;
        }
        CJsonStringUniquePtr printed(cJSON_PrintUnformatted(items_item));
        if (printed == nullptr) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Failed to serialize items");
            return;
        }
        bool ok = callbacks_.on_schedule_replace && callbacks_.on_schedule_replace(printed.get());
        PublishAckDirect(client, ack_topic, req_id, cmd, ok,
                         ok ? "Schedule updated" : "Failed to save schedule");
        return;
    }

    if (cmd == "wifi_list") {
        auto list = SsidManager::GetInstance().GetSsidList();
        CJsonUniquePtr arr(cJSON_CreateArray());
        if (arr != nullptr) {
            for (size_t i = 0; i < list.size(); ++i) {
                cJSON* obj = cJSON_CreateObject();
                if (obj != nullptr) {
                    cJSON_AddNumberToObject(obj, "index", static_cast<double>(i));
                    cJSON_AddStringToObject(obj, "ssid", list[i].ssid.c_str());
                    cJSON_AddItemToArray(arr.get(), obj);
                }
            }
        }
        CJsonStringUniquePtr printed(arr != nullptr ? cJSON_PrintUnformatted(arr.get()) : nullptr);
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "",
                         printed != nullptr ? std::string(printed.get()) : "[]");
        return;
    }

    if (cmd == "wifi_scan") {
        if (!callbacks_.on_wifi_scan) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Wi-Fi scan not supported");
            return;
        }
        if (wifi_scan_in_progress_.exchange(true)) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false,
                             "Wi-Fi scan already in progress");
            return;
        }
        struct WifiScanCtx {
            RemoteMqttClient* self;
            std::string req_id;
            std::string cmd;
        };
        auto* ctx = new WifiScanCtx{this, req_id, cmd};
        BaseType_t created = xTaskCreate(
            [](void* arg) {
                std::unique_ptr<WifiScanCtx> task_ctx(static_cast<WifiScanCtx*>(arg));
                std::string json = task_ctx->self->callbacks_.on_wifi_scan();
                task_ctx->self->wifi_scan_in_progress_.store(false);
                task_ctx->self->PublishAckAsync(task_ctx->req_id, task_ctx->cmd, true, "", json);
                vTaskDelete(nullptr);
            },
            "mqtt_wifi_scan", 4096, ctx, 2, nullptr);
        if (created != pdPASS) {
            delete ctx;
            wifi_scan_in_progress_.store(false);
            PublishAckDirect(client, ack_topic, req_id, cmd, false,
                             "Failed to start Wi-Fi scan task");
        }
        return;
    }

    if (cmd == "wifi_add") {
        cJSON* ssid_item = cJSON_GetObjectItem(root.get(), "ssid");
        cJSON* pass_item = cJSON_GetObjectItem(root.get(), "password");
        if (!cJSON_IsString(ssid_item) || ssid_item->valuestring == nullptr) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing ssid field");
            return;
        }
        std::string ssid = ssid_item->valuestring;
        std::string pass = (cJSON_IsString(pass_item) && pass_item->valuestring != nullptr)
                               ? pass_item->valuestring
                               : "";
        std::string msg;
        bool ok = callbacks_.on_wifi_add && callbacks_.on_wifi_add(ssid, pass, msg);
        PublishAckDirect(client, ack_topic, req_id, cmd, ok, msg);
        return;
    }

    if (cmd == "wifi_select" || cmd == "wifi_delete") {
        cJSON* idx_item = cJSON_GetObjectItem(root.get(), "index");
        cJSON* ssid_item = cJSON_GetObjectItem(root.get(), "ssid");
        int index = cJSON_IsNumber(idx_item) ? idx_item->valueint : -1;
        std::string ssid = (cJSON_IsString(ssid_item) && ssid_item->valuestring != nullptr)
                               ? ssid_item->valuestring
                               : "";
        if (index < 0 && ssid.empty()) {
            PublishAckDirect(client, ack_topic, req_id, cmd, false, "Missing index or ssid");
            return;
        }
        std::string msg;
        bool ok = false;
        if (cmd == "wifi_select") {
            ok = callbacks_.on_wifi_select && callbacks_.on_wifi_select(index, ssid, msg);
        } else {
            ok = callbacks_.on_wifi_delete && callbacks_.on_wifi_delete(index, ssid, msg);
        }
        PublishAckDirect(client, ack_topic, req_id, cmd, ok, msg);
        if (cmd == "wifi_select" && ok) {
            if (reboot_timer_ != nullptr) {
                esp_timer_stop(reboot_timer_);
                esp_timer_start_once(reboot_timer_, kRebootDelayUs);
            } else {
                Application::GetInstance().Schedule([]() { Application::GetInstance().Reboot(); });
            }
        }
        return;
    }

    if (cmd == "wifi_config_mode") {
        PublishAckDirect(client, ack_topic, req_id, cmd, true,
                         "Entering Wi-Fi AP config / Offline control mode");
        if (callbacks_.on_wifi_config_mode) {
            callbacks_.on_wifi_config_mode();
        }
        return;
    }

    if (cmd == "reboot") {
        PublishAckDirect(client, ack_topic, req_id, cmd, true, "Rebooting");
        if (reboot_timer_ != nullptr) {
            esp_timer_stop(reboot_timer_);
            esp_timer_start_once(reboot_timer_, kRebootDelayUs);
        } else {
            Application::GetInstance().Schedule([]() { Application::GetInstance().Reboot(); });
        }
        return;
    }

    PublishAckDirect(client, ack_topic, req_id, cmd, false, "Unknown cmd: " + cmd);
}
