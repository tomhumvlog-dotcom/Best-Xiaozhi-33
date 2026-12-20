#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include <esp_http_server.h>
#include <mutex>

class WebServer {
public:
    static WebServer& GetInstance() {
        static WebServer instance;
        return instance;
    }
    
    void Start(uint16_t port = 80);
    void Stop();
    void RestartOnPort(uint16_t port);
    uint16_t GetPort() const;

private:
    WebServer() = default;
    ~WebServer();

    void StartLocked(uint16_t port);
    void StopLocked();
    static bool VerifyAuthToken(httpd_req_t *req);

    mutable std::mutex mutex_;
    httpd_handle_t server_ = nullptr;
    uint16_t current_port_ = 80;
    
    static esp_err_t RootGetHandler(httpd_req_t *req);
    static esp_err_t VolumeGetHandler(httpd_req_t *req);
    static esp_err_t VolumePostHandler(httpd_req_t *req);
    static esp_err_t ChatTogglePostHandler(httpd_req_t *req);
    static esp_err_t ChatTextPostHandler(httpd_req_t *req);
    static esp_err_t PlayAudioPostHandler(httpd_req_t *req);
    static esp_err_t StateGetHandler(httpd_req_t *req);
    static esp_err_t InfoGetHandler(httpd_req_t *req);
    static esp_err_t EmotionPostHandler(httpd_req_t *req);
    static esp_err_t DisplayModePostHandler(httpd_req_t *req);
    static esp_err_t RebootPostHandler(httpd_req_t *req);
    static esp_err_t StopAudioPostHandler(httpd_req_t *req);
    static esp_err_t ScheduleGetHandler(httpd_req_t *req);
    static esp_err_t SchedulePostHandler(httpd_req_t *req);
    static esp_err_t WifiGetHandler(httpd_req_t *req);
    static esp_err_t WifiPostHandler(httpd_req_t *req);
    static esp_err_t WifiScanGetHandler(httpd_req_t *req);
    static esp_err_t ChatHistoryGetHandler(httpd_req_t *req);
    static esp_err_t ChassisPostHandler(httpd_req_t *req);
    static esp_err_t ControlPostHandler(httpd_req_t *req);
    static esp_err_t MqttGetHandler(httpd_req_t *req);
    static esp_err_t MqttPostHandler(httpd_req_t *req);
};

#endif // WEB_SERVER_H
