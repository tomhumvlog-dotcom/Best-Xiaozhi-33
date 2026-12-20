#ifndef REMOTE_MQTT_CLIENT_H
#define REMOTE_MQTT_CLIENT_H

#include <esp_timer.h>
#include <mqtt_client.h>

#include <atomic>
#include <condition_variable>
#include <expected>
#include <functional>
#include <mutex>
#include <string>

struct RemoteMqttConfig {
    bool enabled = true;
    std::string host;
    int port = 1883;
    bool use_tls = false;
    std::string username;
    std::string password;
    std::string prefix;
    std::string client_id;
    std::string auth_token;
};

struct RemoteMqttCallbacks {
    std::function<bool(const std::string& action, int duration_ms)> on_chassis;
    std::function<bool(bool on, int blink_ms)> on_light;
    std::function<bool()> is_light_on;
    std::function<int()> get_light_blink_ms;
    std::function<bool(const std::string& mode, int interval_ms)> on_display_mode;
    std::function<bool()> is_animated_mode;
    std::function<std::string()> on_schedule_list;
    std::function<std::string(const std::string& title, const std::string& time,
                              const std::string& repeat, bool& ok)>
        on_schedule_add;
    std::function<std::string(int id, bool& ok)> on_schedule_delete;
    std::function<bool(const std::string& items_json)> on_schedule_replace;
    std::function<std::string()> on_wifi_scan;
    std::function<bool(const std::string& ssid, const std::string& password, std::string& msg)>
        on_wifi_add;
    std::function<bool(int index, const std::string& ssid, std::string& msg)> on_wifi_select;
    std::function<bool(int index, const std::string& ssid, std::string& msg)> on_wifi_delete;
    std::function<void()> on_wifi_config_mode;
};

class RemoteMqttClient {
public:
    explicit RemoteMqttClient(RemoteMqttCallbacks callbacks);
    ~RemoteMqttClient();

    RemoteMqttClient(const RemoteMqttClient&) = delete;
    RemoteMqttClient& operator=(const RemoteMqttClient&) = delete;

    void OnNetworkConnected();
    void OnNetworkDisconnected();
    void Reload();

    bool IsConnected() const;
    std::string GetStatusJson() const;
    std::expected<std::string, std::string> DetectObjects(const std::string& question);

    static RemoteMqttConfig LoadConfig();
    static std::string GetDefaultPrefix();

private:
    RemoteMqttCallbacks callbacks_;
    mutable std::recursive_mutex lifecycle_mutex_;
    mutable std::mutex state_mutex_;
    std::mutex vision_mutex_;
    std::condition_variable vision_cv_;
    std::string vision_response_id_;
    std::string vision_response_;
    bool vision_response_ready_ = false;

    esp_mqtt_client_handle_t client_ = nullptr;
    esp_timer_handle_t telemetry_timer_ = nullptr;
    esp_timer_handle_t reboot_timer_ = nullptr;

    RemoteMqttConfig config_;
    std::string cmd_topic_;
    std::string status_topic_;
    std::string state_topic_;
    std::string ack_topic_;

    bool network_connected_ = false;
    bool connected_ = false;
    std::atomic<bool> wifi_scan_in_progress_{false};
    std::string last_error_;

    std::string rx_topic_;
    std::string rx_payload_;

    void StartLocked();
    void StopLocked();

    static void MqttEventHandler(void* handler_args, esp_event_base_t base, int32_t event_id,
                                 void* event_data);
    void HandleEvent(esp_mqtt_event_handle_t event);
    void HandleCommandMessage(esp_mqtt_client_handle_t client, const std::string& topic,
                              const std::string& payload);

    void PublishStateAsync();
    bool PublishRaw(const std::string& topic, const std::string& payload, int qos = 0,
                    int retain = 0);
    static void PublishAckDirect(esp_mqtt_client_handle_t client, const std::string& topic,
                                 const std::string& req_id, const std::string& cmd, bool ok,
                                 const std::string& message, const std::string& data_json = "");
    void PublishAckAsync(const std::string& req_id, const std::string& cmd, bool ok,
                         const std::string& message, const std::string& data_json = "");

    std::string BuildStateJson() const;

    static void TelemetryTimerCallback(void* arg);
    static void RebootTimerCallback(void* arg);
    static std::string TrimSlashes(const std::string& value);
    static std::string GetMacHex6();
};

#endif  // REMOTE_MQTT_CLIENT_H
