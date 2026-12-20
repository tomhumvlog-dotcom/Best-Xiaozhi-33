#include "web_server.h"
#include "application.h"
#include "assets/lang_config.h"
#include "board.h"
#include "audio_codec.h"
#include "display.h"
#include "audio_service.h"
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <esp_netif.h>
#include "settings.h"
#include "ssid_manager.h"
#include "display/oled_display.h"
#include <esp_wifi.h>
static const char* TAG = "WebServer";

static const char* INDEX_HTML = R"rawliteral(
<!DOCTYPE html>
<html lang="vi">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Bảng điều khiển Robot Xiaozhi</title>
    
    <link href="https://fonts.googleapis.com/css2?family=Inter:wght@300;400;500;600;700&display=swap" rel="stylesheet">
    <script src="https://cdn.tailwindcss.com"></script>
    <link rel="stylesheet" href="https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.4.0/css/all.min.css">
    
    <script>
        tailwind.config = {
            theme: {
                extend: {
                    fontFamily: { sans: ['Inter', 'sans-serif'], },
                    colors: {
                        brand: { 50: '#ecfeff', 100: '#cffafe', 400: '#22d3ee', 500: '#06b6d4', 600: '#0891b2', 900: '#164e63', }
                    }
                }
            }
        }
    </script>
    <style>
        ::-webkit-scrollbar { width: 8px; height: 8px; }
        ::-webkit-scrollbar-track { background: #111827; }
        ::-webkit-scrollbar-thumb { background: #374151; border-radius: 4px; }
        ::-webkit-scrollbar-thumb:hover { background: #4B5563; }
        @keyframes slideInRight { from { transform: translateX(100%); opacity: 0; } to { transform: translateX(0); opacity: 1; } }
        @keyframes fadeOut { from { opacity: 1; } to { opacity: 0; } }
        .toast-enter { animation: slideInRight 0.3s ease-out forwards; }
        .toast-exit { animation: fadeOut 0.3s ease-out forwards; }
        .animate-fade-in { animation: fadeIn 0.3s ease-in-out; }
        @keyframes fadeIn { from { opacity: 0; transform: translateY(5px); } to { opacity: 1; transform: translateY(0); } }
        /* Minimal offline fallback when Tailwind CDN is unavailable in AP mode */
        body { background: #030712; color: #e5e7eb; margin: 0; font-family: system-ui, -apple-system, sans-serif; }
        .hidden { display: none; }
        aside { background: #111827; padding: 12px; min-width: 220px; }
        button { cursor: pointer; border: 1px solid #374151; background: #1f2937; color: #f9fafb; border-radius: 8px; padding: 8px 12px; }
        input, select { background: #1f2937; color: #f9fafb; border: 1px solid #374151; border-radius: 8px; padding: 8px 10px; box-sizing: border-box; }
    </style>
</head>
<body class="bg-gray-950 text-gray-200 font-sans h-screen flex overflow-hidden">

    <div id="mobile-overlay" class="fixed inset-0 bg-black bg-opacity-50 z-20 hidden md:hidden transition-opacity" onclick="toggleSidebar()"></div>

    <aside id="sidebar" class="bg-gray-900 border-r border-gray-800 w-64 flex-shrink-0 fixed md:relative z-30 h-full transition-transform transform -translate-x-full md:translate-x-0 duration-300 flex flex-col">
        <div class="h-16 flex items-center px-6 border-b border-gray-800">
            <i class="fa-solid fa-robot text-brand-400 text-2xl mr-3"></i>
            <span class="text-white font-bold text-lg tracking-wider">XIAOZHI<span class="text-brand-400"> OS</span></span>
            <button class="ml-auto text-gray-400 md:hidden hover:text-white" onclick="toggleSidebar()"><i class="fa-solid fa-xmark"></i></button>
        </div>

        <nav class="flex-1 overflow-y-auto py-4">
            <ul class="space-y-1 px-3">
                <li><button class="nav-btn w-full flex items-center px-3 py-2.5 rounded-lg text-brand-400 bg-brand-900/30 transition-colors" data-target="view-dashboard"><i class="fa-solid fa-chart-pie w-6 text-center mr-2"></i><span class="font-medium text-sm">Tổng quan</span></button></li>
                <li><button class="nav-btn w-full flex items-center px-3 py-2.5 rounded-lg text-gray-400 hover:text-white hover:bg-gray-800 transition-colors" data-target="view-network"><i class="fa-solid fa-wifi w-6 text-center mr-2"></i><span class="font-medium text-sm">Mạng Wi-Fi</span></button></li>
                <li><button class="nav-btn w-full flex items-center px-3 py-2.5 rounded-lg text-gray-400 hover:text-white hover:bg-gray-800 transition-colors" data-target="view-mqtt"><i class="fa-solid fa-cloud w-6 text-center mr-2"></i><span class="font-medium text-sm">MQTT Từ xa</span></button></li>
                <li><button class="nav-btn w-full flex items-center px-3 py-2.5 rounded-lg text-gray-400 hover:text-white hover:bg-gray-800 transition-colors" data-target="view-voice"><i class="fa-solid fa-volume-high w-6 text-center mr-2"></i><span class="font-medium text-sm">Âm thanh</span></button></li>
                <li><button class="nav-btn w-full flex items-center px-3 py-2.5 rounded-lg text-gray-400 hover:text-white hover:bg-gray-800 transition-colors" data-target="view-schedule"><i class="fa-solid fa-calendar-check w-6 text-center mr-2"></i><span class="font-medium text-sm">Lịch biểu</span></button></li>
                <li><button class="nav-btn w-full flex items-center px-3 py-2.5 rounded-lg text-gray-400 hover:text-white hover:bg-gray-800 transition-colors" data-target="view-system"><i class="fa-solid fa-microchip w-6 text-center mr-2"></i><span class="font-medium text-sm">Hệ thống</span></button></li>
            </ul>
        </nav>
    </aside>

    <main class="flex-1 flex flex-col min-w-0 overflow-hidden relative">
        <header class="h-16 flex items-center justify-between px-6 bg-gray-900 border-b border-gray-800 z-10">
            <div class="flex items-center">
                <button class="mr-4 text-gray-400 hover:text-white md:hidden" onclick="toggleSidebar()"><i class="fa-solid fa-bars text-xl"></i></button>
                <h1 id="page-title" class="text-lg font-semibold text-white">Tổng quan</h1>
            </div>
            <div class="flex items-center space-x-4">
                <div class="flex items-center text-sm text-green-400 bg-green-400/10 px-3 py-1.5 rounded-full border border-green-500/20">
                    <span class="w-2 h-2 rounded-full bg-green-400 mr-2 animate-pulse"></span> Đã kết nối
                </div>
            </div>
        </header>

        <div class="flex-1 overflow-y-auto p-4 md:p-6 lg:p-8">
            <div class="max-w-5xl mx-auto">

                <!-- Dashboard -->
                <div id="view-dashboard" class="view-section block animate-fade-in">
                    <div class="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-4 gap-6 mb-8">
                        <div class="bg-gray-900 border border-gray-800 rounded-xl p-5 shadow-lg relative overflow-hidden">
                            <h3 class="text-gray-400 text-sm font-medium mb-1">Trạng thái</h3>
                            <span id="status-text" class="text-xl font-bold text-white">Đang tải...</span>
                        </div>
                        <div class="bg-gray-900 border border-gray-800 rounded-xl p-5 shadow-lg relative overflow-hidden">
                            <h3 class="text-gray-400 text-sm font-medium mb-1">Dung lượng Pin</h3>
                            <span id="battery-text" class="text-2xl font-bold text-white">--%</span>
                            <div class="w-full bg-gray-700 rounded-full h-1.5 mt-4"><div id="battery-bar" class="bg-brand-500 h-1.5 rounded-full" style="width: 0%"></div></div>
                        </div>
                        <div class="bg-gray-900 border border-gray-800 rounded-xl p-5 shadow-lg relative overflow-hidden">
                            <h3 class="text-gray-400 text-sm font-medium mb-1">Địa chỉ IP</h3>
                            <span id="ip-text" class="text-xl font-bold text-white font-mono">...</span>
                        </div>
                        <div class="bg-gray-900 border border-gray-800 rounded-xl p-5 shadow-lg relative overflow-hidden">
                            <h3 class="text-gray-400 text-sm font-medium mb-1">Thời gian hoạt động</h3>
                            <span id="uptime-text" class="text-2xl font-bold text-white">--h --m</span>
                        </div>
                    </div>
                    
                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg mt-6">
                        <h2 class="text-lg font-medium text-white mb-4">Lịch sử trò chuyện</h2>
                        <div id="chat-history" class="bg-gray-800 border border-gray-700 rounded-lg p-4 h-64 overflow-y-auto flex flex-col space-y-3">
                            <div class="text-gray-500 text-center text-sm">Chưa có tin nhắn</div>
                        </div>
                    </div>

                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg mt-6">
                        <h2 class="text-lg font-medium text-white mb-4">Hành động nhanh</h2>
                        <div class="grid grid-cols-2 md:grid-cols-6 gap-4">
                            <button onclick="toggleChat()" class="bg-brand-600/20 text-brand-400 border border-brand-500/30 hover:bg-brand-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-microphone text-2xl mb-2"></i> Đánh thức
                            </button>
                            <button onclick="playAudioPrompt()" class="bg-purple-600/20 text-purple-400 border border-purple-500/30 hover:bg-purple-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-music text-2xl mb-2"></i> Phát nhạc
                            </button>
                            <button onclick="setDisplayMode('animated')" class="bg-blue-600/20 text-blue-400 border border-blue-500/30 hover:bg-blue-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-eye text-2xl mb-2"></i> Sinh động
                            </button>
                            <button onclick="setDisplayMode('default')" class="bg-gray-600/20 text-gray-400 border border-gray-500/30 hover:bg-gray-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-image text-2xl mb-2"></i> Mặc định
                            </button>
                            <button onclick="stopAudio()" class="bg-red-600/20 text-red-400 border border-red-500/30 hover:bg-red-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-stop text-2xl mb-2"></i> Dừng tiếng
                            </button>
                            <select id="quick-emotion" onchange="setEmotion(this.value)" class="w-full bg-orange-600/20 text-orange-400 border border-orange-500/30 hover:bg-orange-600/30 font-medium py-3 px-2 rounded-lg text-center cursor-pointer">
                                <option value="" disabled selected>Đổi cảm xúc...</option>
                                <option value="neutral" class="bg-gray-900">Bình thường</option>
                                <option value="happy" class="bg-gray-900">Vui vẻ</option>
                                <option value="sad" class="bg-gray-900">Buồn</option>
                                <option value="angry" class="bg-gray-900">Tức giận</option>
                                <option value="sleepy" class="bg-gray-900">Buồn ngủ</option>
                            </select>
                        </div>
                    </div>

                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg mt-6">
                        <div class="flex flex-col sm:flex-row sm:items-center sm:justify-between gap-3 mb-4">
                            <h2 class="text-lg font-medium text-white">Điều khiển xe (Test Motor)</h2>
                            <div class="flex items-center space-x-2 text-sm text-gray-400">
                                <span>Thời gian:</span>
                                <select id="chassis-duration" class="bg-gray-800 border border-gray-700 rounded-lg px-3 py-1.5 text-white focus:outline-none focus:border-brand-500">
                                    <option value="500">0.5 giây</option>
                                    <option value="1000" selected>1 giây</option>
                                    <option value="2000">2 giây</option>
                                    <option value="5000">5 giây</option>
                                </select>
                            </div>
                        </div>
                        <div class="grid grid-cols-3 gap-3 max-w-xs mx-auto">
                            <div></div>
                            <button onclick="controlChassis('forward')" class="bg-emerald-600/20 text-emerald-400 border border-emerald-500/30 hover:bg-emerald-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-arrow-up text-xl mb-1"></i> Tiến
                            </button>
                            <div></div>
                            <button onclick="controlChassis('left')" class="bg-sky-600/20 text-sky-400 border border-sky-500/30 hover:bg-sky-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-arrow-left text-xl mb-1"></i> Trái
                            </button>
                            <button onclick="controlChassis('stop')" class="bg-red-600/20 text-red-400 border border-red-500/30 hover:bg-red-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-stop text-xl mb-1"></i> Dừng
                            </button>
                            <button onclick="controlChassis('right')" class="bg-sky-600/20 text-sky-400 border border-sky-500/30 hover:bg-sky-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-arrow-right text-xl mb-1"></i> Phải
                            </button>
                            <div></div>
                            <button onclick="controlChassis('backward')" class="bg-amber-600/20 text-amber-400 border border-amber-500/30 hover:bg-amber-600/30 font-medium py-3 px-4 rounded-lg flex flex-col items-center">
                                <i class="fa-solid fa-arrow-down text-xl mb-1"></i> Lùi
                            </button>
                            <div></div>
                        </div>
                    </div>
                </div>

                <!-- Voice -->
                <div id="view-voice" class="view-section hidden">
                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg max-w-2xl mx-auto">
                        <div class="flex items-center mb-6"><div class="w-10 h-10 rounded-full bg-pink-500/20 text-pink-400 flex items-center justify-center mr-4"><i class="fa-solid fa-volume-high text-xl"></i></div>
                            <div><h2 class="text-xl font-semibold text-white">Âm thanh & Giọng nói</h2><p class="text-sm text-gray-400">Điều chỉnh mức âm lượng của thiết bị</p></div>
                        </div>
                        <div class="space-y-8">
                            <div>
                                <div class="flex justify-between mb-2"><label class="text-sm font-medium text-gray-300">Âm lượng (Volume)</label><span id="vol-val" class="text-sm text-pink-400 font-mono">50%</span></div>
                                <input type="range" id="volume" min="0" max="100" value="50" onchange="setVolume(this.value)" oninput="document.getElementById('vol-val').innerText = this.value + '%'" class="w-full h-2 bg-gray-700 rounded-lg appearance-none cursor-pointer accent-pink-500">
                            </div>
                            <div class="pt-6 border-t border-gray-800">
                                <h3 class="text-white font-medium mb-3">Phát nhạc từ Link (OGG/Opus)</h3>
                                <div class="flex space-x-2">
                                    <input type="text" id="audio-url" placeholder="Nhập URL bài hát (https://raw.githubusercontent.com/.../song.ogg)" class="flex-1 bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-sm text-white focus:outline-none focus:border-brand-500">
                                </div>
                                <div class="flex space-x-2 mt-3">
                                    <button onclick="playMusicUrl()" class="bg-brand-600 hover:bg-brand-500 text-white font-medium py-2 px-4 rounded-lg flex-1"><i class="fa-solid fa-play mr-2"></i> Phát nhạc</button>
                                    <button onclick="stopMusic()" class="bg-gray-700 hover:bg-gray-600 text-white font-medium py-2 px-4 rounded-lg flex-1"><i class="fa-solid fa-stop mr-2"></i> Dừng</button>
                                </div>
                            </div>
                            <div class="pt-6 border-t border-gray-800 mt-6">
                                <h3 class="text-white font-medium mb-3">Kho nhạc Github (xiaozhi-music)</h3>
                                <div class="flex space-x-2">
                                    <select id="github-song-select" class="flex-1 bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-sm text-white focus:outline-none focus:border-brand-500">
                                        <option value="">Đang tải danh sách...</option>
                                    </select>
                                    <button onclick="playGithubMusic()" class="bg-brand-600 hover:bg-brand-500 text-white font-medium py-2 px-4 rounded-lg"><i class="fa-solid fa-play"></i></button>
                                </div>
                                <p class="text-xs text-gray-500 mt-2">Danh sách lấy trực tiếp từ repo tomhumvlog-dotcom/xiaozhi-music</p>
                            </div>
                        </div>
                    </div>
                </div>

                <!-- Schedule -->
                <div id="view-schedule" class="view-section hidden">
                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg max-w-3xl mx-auto">
                        <div class="flex items-center mb-6"><div class="w-10 h-10 rounded-full bg-blue-500/20 text-blue-400 flex items-center justify-center mr-4"><i class="fa-solid fa-calendar-check text-xl"></i></div>
                            <div><h2 class="text-xl font-semibold text-white">Lịch biểu & Báo thức</h2><p class="text-sm text-gray-400">Robot sẽ thức dậy và nhắc nhở vào thời gian này</p></div>
                        </div>
                        
                        <div class="bg-gray-950 p-4 rounded-lg border border-gray-800 mb-6">
                            <h3 class="text-white font-medium mb-3">Thêm nhắc nhở mới</h3>
                            <div class="grid grid-cols-1 md:grid-cols-12 gap-4">
                                <div class="md:col-span-6">
                                    <input type="text" id="sched-title" placeholder="Nội dung (VD: Uống thuốc, Dậy đi học)" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                </div>
                                <div class="md:col-span-4">
                                    <input type="datetime-local" id="sched-time" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                </div>
                                <div class="md:col-span-2">
                                    <button onclick="addSchedule()" class="w-full bg-brand-600 hover:bg-brand-500 text-white font-medium py-2 rounded-lg">Thêm</button>
                                </div>
                            </div>
                        </div>

                        <div>
                            <h3 class="text-gray-400 text-sm font-medium mb-3 uppercase tracking-wider">Danh sách nhắc nhở</h3>
                            <div id="schedule-list" class="space-y-2">
                                <!-- JS will populate this -->
                            </div>
                        </div>
                    </div>
                </div>

                <!-- Network -->
                <div id="view-network" class="view-section hidden">
                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg max-w-2xl mx-auto">
                        <div class="flex items-center mb-6"><div class="w-10 h-10 rounded-full bg-green-500/20 text-green-400 flex items-center justify-center mr-4"><i class="fa-solid fa-wifi text-xl"></i></div>
                            <div><h2 class="text-xl font-semibold text-white">Mạng Wi-Fi</h2><p class="text-sm text-gray-400">Kết nối XiaoZhi với Internet</p></div>
                        </div>
                        <div class="space-y-4">
                            <div>
                                <label class="text-sm font-medium text-gray-300 block mb-1">Tên Wi-Fi (SSID)</label>
                                <div class="flex space-x-2">
                                    <input type="text" id="wifi-ssid" placeholder="Nhập tên mạng" class="flex-1 bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                    <button onclick="scanWifi()" class="bg-gray-700 hover:bg-gray-600 text-white font-medium py-2 px-3 rounded-lg"><i class="fa-solid fa-rotate-right"></i> Quét</button>
                                </div>
                                <select id="wifi-scan-results" onchange="document.getElementById('wifi-ssid').value = this.value; this.classList.add('hidden')" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500 mt-2 hidden">
                                    <option value="">Chọn WiFi quét được...</option>
                                </select>
                            </div>
                            <div>
                                <label class="text-sm font-medium text-gray-300 block mb-1">Mật khẩu</label>
                                <input type="password" id="wifi-pass" placeholder="Nhập mật khẩu" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                            </div>
                            <button onclick="saveWifi()" class="w-full bg-brand-600 hover:bg-brand-500 text-white font-medium py-2 rounded-lg mt-4"><i class="fa-solid fa-save mr-2"></i> Lưu cấu hình mạng</button>
                            <button onclick="enterWifiConfigAp()" class="w-full bg-amber-600/20 hover:bg-amber-600/30 text-amber-300 border border-amber-500/30 font-medium py-2 rounded-lg"><i class="fa-solid fa-tower-broadcast mr-2"></i> Mở AP cấu hình lại Wi-Fi / Chế độ Offline</button>
                        </div>
                        <div class="mt-8">
                            <h3 class="text-gray-400 text-sm font-medium mb-3">DANH SÁCH ĐÃ LƯU</h3>
                            <div id="wifi-list" class="space-y-2">
                                <!-- JS will populate this -->
                            </div>
                        </div>
                    </div>
                </div>


                <!-- MQTT -->
                <div id="view-mqtt" class="view-section hidden">
                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg max-w-2xl mx-auto">
                        <div class="flex items-center justify-between mb-6">
                            <div class="flex items-center">
                                <div class="w-10 h-10 rounded-full bg-brand-500/20 text-brand-400 flex items-center justify-center mr-4"><i class="fa-solid fa-cloud text-xl"></i></div>
                                <div><h2 class="text-xl font-semibold text-white">MQTT Điều khiển từ xa</h2><p class="text-sm text-gray-400">Kết nối Broker để điều khiển robot qua Web/Mobile từ xa</p></div>
                            </div>
                            <span id="mqtt-status-badge" class="text-xs px-3 py-1 rounded-full bg-gray-800 text-gray-400 border border-gray-700">Đang kiểm tra...</span>
                        </div>
                        <div id="mqtt-error-box" class="hidden mb-4 p-3 rounded-lg bg-red-900/30 border border-red-700/50 text-red-300 text-xs"></div>
                        <div id="mqtt-sec-warn" class="hidden mb-4 p-3 rounded-lg bg-amber-900/30 border border-amber-600/40 text-amber-200 text-xs"></div>
                        <div class="space-y-4">
                            <label class="flex items-center space-x-3 cursor-pointer">
                                <input type="checkbox" id="mqtt-enabled" class="w-4 h-4 accent-brand-500">
                                <span class="text-sm font-medium text-gray-200">Bật MQTT điều khiển từ xa</span>
                            </label>
                            <div>
                                <label class="text-sm font-medium text-gray-300 block mb-1">Preset Broker nhanh</label>
                                <select id="mqtt-preset" onchange="applyMqttPreset(this.value)" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-sm text-white focus:outline-none focus:border-brand-500">
                                    <option value="">-- Chọn mẫu cấu hình --</option>
                                    <option value="emqx_cloud">EMQX Cloud Serverless (MQTTS 8883 - Khuyên dùng)</option>
                                    <option value="emqx_public_tls">EMQX Public (MQTTS 8883 - Fallback, cần Token)</option>
                                    <option value="emqx_public_tcp">EMQX Public (TCP 1883 - Chỉ debug LAN/nội bộ)</option>
                                </select>
                            </div>
                            <div class="grid grid-cols-1 md:grid-cols-3 gap-3">
                                <div class="md:col-span-2">
                                    <label class="text-sm font-medium text-gray-300 block mb-1">MQTT Broker Host</label>
                                    <input type="text" id="mqtt-host" placeholder="xxxxxxxx.emqxsl.com hoặc broker.emqx.io" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                </div>
                                <div>
                                    <label class="text-sm font-medium text-gray-300 block mb-1">Port</label>
                                    <input type="number" id="mqtt-port" min="1" max="65535" placeholder="8883" onchange="if(this.value=='8883') document.getElementById('mqtt-tls').checked=true;" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                </div>
                            </div>
                            <label class="flex items-center space-x-3 cursor-pointer">
                                <input type="checkbox" id="mqtt-tls" class="w-4 h-4 accent-brand-500">
                                <span class="text-sm text-gray-300">Dùng TLS/SSL (MQTTS, thường dùng port 8883)</span>
                            </label>
                            <div class="grid grid-cols-1 md:grid-cols-2 gap-3">
                                <div>
                                    <label class="text-sm font-medium text-gray-300 block mb-1">Topic Prefix</label>
                                    <div class="flex space-x-2">
                                        <input type="text" id="mqtt-prefix" placeholder="xz/xxxxxxxxxxxx" class="flex-1 min-w-0 bg-gray-800 border border-gray-700 rounded-lg px-3 py-2 text-white font-mono text-sm focus:outline-none focus:border-brand-500">
                                        <button type="button" onclick="generateRandomPrefix()" class="bg-gray-700 hover:bg-gray-600 text-xs text-white px-3 rounded-lg whitespace-nowrap" title="Tạo prefix ngẫu nhiên">Ngẫu nhiên</button>
                                    </div>
                                </div>
                                <div>
                                    <label class="text-sm font-medium text-gray-300 block mb-1">Client ID</label>
                                    <input type="text" id="mqtt-client-id" placeholder="xiaozhi-esp32-xxxxxx" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white font-mono text-sm focus:outline-none focus:border-brand-500">
                                </div>
                            </div>
                            <div class="grid grid-cols-1 md:grid-cols-2 gap-3">
                                <div>
                                    <label class="text-sm font-medium text-gray-300 block mb-1">Username (tùy chọn)</label>
                                    <input type="text" id="mqtt-user" placeholder="Để trống nếu không dùng" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                </div>
                                <div>
                                    <label class="text-sm font-medium text-gray-300 block mb-1">Password (tùy chọn)</label>
                                    <input type="password" id="mqtt-pass" placeholder="Để trống để giữ nguyên" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                    <label class="flex items-center space-x-2 mt-1.5 cursor-pointer">
                                        <input type="checkbox" id="mqtt-clear-pass" class="w-3.5 h-3.5 accent-red-500">
                                        <span class="text-xs text-gray-400">Xóa mật khẩu đã lưu</span>
                                    </label>
                                </div>
                            </div>
                            <div>
                                <label class="text-sm font-medium text-gray-300 block mb-1">Auth Token / PIN lệnh (tùy chọn — khuyên dùng khi xài Public Broker)</label>
                                <input type="password" id="mqtt-token" placeholder="Để trống để giữ nguyên" class="w-full bg-gray-800 border border-gray-700 rounded-lg px-4 py-2 text-white focus:outline-none focus:border-brand-500">
                                <label class="flex items-center space-x-2 mt-1.5 cursor-pointer">
                                    <input type="checkbox" id="mqtt-clear-token" class="w-3.5 h-3.5 accent-red-500">
                                    <span class="text-xs text-gray-400">Xóa Auth Token đã lưu</span>
                                </label>
                            </div>
                            <div class="grid grid-cols-1 md:grid-cols-2 gap-3">
                                <button onclick="saveMqtt()" class="w-full bg-brand-600 hover:bg-brand-500 text-white font-medium py-2.5 rounded-lg"><i class="fa-solid fa-save mr-2"></i> Lưu & Kết nối lại MQTT</button>
                                <button type="button" onclick="copyShareConfigJson()" class="w-full bg-gray-800 hover:bg-gray-700 text-cyan-300 border border-gray-700 font-medium py-2.5 rounded-lg"><i class="fa-solid fa-copy mr-2"></i> Copy Config JSON</button>
                            </div>
                        </div>
                        <div class="mt-6 p-4 bg-gray-950 border border-gray-800 rounded-lg text-xs space-y-1.5 font-mono text-gray-300">
                            <div class="text-gray-400 font-sans font-semibold mb-2">Topics đang sử dụng:</div>
                            <div>Gửi lệnh (Sub): <span id="mqtt-topic-cmd" class="text-brand-400">-</span></div>
                            <div>Trạng thái (Pub): <span id="mqtt-topic-state" class="text-emerald-400">-</span></div>
                            <div>Phản hồi (Pub): <span id="mqtt-topic-ack" class="text-sky-400">-</span></div>
                            <div>Online/LWT (Pub): <span id="mqtt-topic-status" class="text-amber-400">-</span></div>
                        </div>
                    </div>
                </div>

                <div id="view-system" class="view-section hidden">
                    <div class="bg-gray-900 border border-gray-800 rounded-xl p-6 shadow-lg max-w-3xl mx-auto">
                        <h2 class="text-xl font-semibold text-white mb-6">Hệ thống</h2>
                        <div class="flex flex-col md:flex-row md:items-center justify-between p-4 bg-gray-950 border border-gray-800 rounded-lg">
                            <div><h3 class="text-white font-medium mb-1">Khởi động lại Robot</h3></div>
                            <button onclick="triggerReboot()" class="bg-gray-700 hover:bg-gray-600 text-white font-medium py-2 px-4 rounded-lg">Khởi động lại</button>
                        </div>
                    </div>
                </div>

            </div>
        </div>
    </main>

    <div id="toast-container" class="fixed bottom-6 right-6 z-50 flex flex-col space-y-3"></div>

    <script>
        function getLocalAuthToken() {
            try { return sessionStorage.getItem('xiaozhi_local_auth_token') || ''; } catch (e) { return ''; }
        }
        function setLocalAuthToken(val) {
            try { sessionStorage.setItem('xiaozhi_local_auth_token', val || ''); } catch (e) {}
        }
        async function authFetch(url, options = {}) {
            const headers = Object.assign({}, options.headers || {});
            const tok = getLocalAuthToken();
            if (tok) headers['X-Auth-Token'] = tok;
            let res = await fetch(url, Object.assign({}, options, { headers }));
            if (res.status === 401) {
                const entered = prompt('Thiết bị yêu cầu Auth Token / PIN để thay đổi cấu hình:');
                if (entered === null) return res;
                setLocalAuthToken(entered);
                headers['X-Auth-Token'] = entered;
                res = await fetch(url, Object.assign({}, options, { headers }));
            }
            return res;
        }

        const navButtons = document.querySelectorAll('.nav-btn');
        const viewSections = document.querySelectorAll('.view-section');
        const pageTitle = document.getElementById('page-title');

        navButtons.forEach(btn => {
            btn.addEventListener('click', () => {
                const targetId = btn.getAttribute('data-target');
                const titleText = btn.querySelector('span').innerText;
                
                navButtons.forEach(b => {
                    b.classList.remove('text-brand-400', 'bg-brand-900/30');
                    b.classList.add('text-gray-400', 'hover:text-white', 'hover:bg-gray-800');
                });
                btn.classList.remove('text-gray-400', 'hover:text-white', 'hover:bg-gray-800');
                btn.classList.add('text-brand-400', 'bg-brand-900/30');
                pageTitle.innerText = titleText;

                viewSections.forEach(view => {
                    if (view.id === targetId) { view.classList.remove('hidden'); view.classList.add('block', 'animate-fade-in'); } 
                    else { view.classList.add('hidden'); view.classList.remove('block', 'animate-fade-in'); }
                });
                if (targetId === 'view-schedule') {
                    loadSchedules();
                } else if (targetId === 'view-network') {
                    loadWifiList();
                } else if (targetId === 'view-mqtt') {
                    loadMqttConfig();
                }
                if (window.innerWidth < 768) toggleSidebar();
            });
        });

        function toggleSidebar() {
            const sidebar = document.getElementById('sidebar');
            const mobileOverlay = document.getElementById('mobile-overlay');
            if (sidebar.classList.contains('-translate-x-full')) {
                sidebar.classList.remove('-translate-x-full');
                mobileOverlay.classList.remove('hidden');
                setTimeout(() => mobileOverlay.classList.remove('opacity-0'), 10);
            } else {
                sidebar.classList.add('-translate-x-full');
                mobileOverlay.classList.add('opacity-0');
                setTimeout(() => mobileOverlay.classList.add('hidden'), 300);
            }
        }

        function showToast(message, type = 'success') {
            const container = document.getElementById('toast-container');
            const toast = document.createElement('div');
            toast.className = 'toast-enter bg-gray-800 border border-gray-700 text-white px-4 py-3 rounded-lg shadow-xl flex items-center max-w-xs';
            toast.innerHTML = `<span class="text-sm">${message}</span>`;
            container.appendChild(toast);
            setTimeout(() => { toast.classList.remove('toast-enter'); toast.classList.add('toast-exit'); setTimeout(() => toast.remove(), 300); }, 3000);
        }

        function updateState() {
            fetch('/api/state').then(r => r.json()).then(data => {
                document.getElementById('status-text').innerText = data.state;
                document.getElementById('volume').value = data.volume;
                document.getElementById('vol-val').innerText = data.volume + '%';
            }).catch(e => console.error(e));
                
            fetch('/api/info').then(r => r.json()).then(data => {
                if(data.battery >= 0) {
                    document.getElementById('battery-text').innerText = data.battery + '%';
                    document.getElementById('battery-bar').style.width = data.battery + '%';
                } else {
                    document.getElementById('battery-text').innerText = 'Cắm nguồn';
                    document.getElementById('battery-bar').style.width = '100%';
                }
                const hours = Math.floor(data.uptime / 3600);
                const minutes = Math.floor((data.uptime % 3600) / 60);
                document.getElementById('uptime-text').innerText = `${hours}h ${minutes}m`;
                if(data.ip) document.getElementById('ip-text').innerText = data.ip;
            }).catch(e => console.error(e));

            fetch('/api/chat_history').then(r => r.json()).then(data => {
                const box = document.getElementById('chat-history');
                if(!data || data.length === 0) {
                    box.innerHTML = '<div class="text-gray-500 text-center text-sm">Chưa có tin nhắn</div>';
                    return;
                }
                const isAtBottom = box.scrollHeight - box.scrollTop <= box.clientHeight + 10;
                box.innerHTML = '';
                data.forEach(msg => {
                    const div = document.createElement('div');
                    if (msg.role === 'user') {
                        div.className = 'self-end bg-brand-600 text-white rounded-lg py-2 px-3 max-w-[80%] text-sm break-words';
                        div.innerText = msg.content;
                    } else if (msg.role === 'assistant') {
                        div.className = 'self-start bg-gray-700 text-white rounded-lg py-2 px-3 max-w-[80%] text-sm break-words';
                        div.innerText = msg.content;
                    } else {
                        div.className = 'self-center text-gray-500 text-xs my-1 break-words';
                        div.innerText = msg.content;
                    }
                    box.appendChild(div);
                });
                if (isAtBottom) box.scrollTop = box.scrollHeight;
            }).catch(e => console.error(e));
        }

        function setVolume(val) { fetch('/api/volume', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ volume: parseInt(val) }) }); }
        function toggleChat() { fetch('/api/chat', { method: 'POST' }); showToast('Đang kích hoạt microphone...'); }
        function playMusicUrl() {
            const url = document.getElementById('audio-url').value.trim();
            if(!url) return showToast('Vui lòng nhập Link bài hát', 'error');
            fetch('/api/play', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ url: url }) });
            showToast('Đang tải và phát nhạc...');
        }
        function stopMusic() { fetch('/api/stop_audio', { method: 'POST' }); showToast('Đã dừng nhạc'); }
        
        function playGithubMusic() {
            const url = document.getElementById('github-song-select').value;
            if(!url) return showToast('Vui lòng chọn bài hát', 'error');
            fetch('/api/play', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ url: url }) });
            showToast('Đang tải bài hát từ Github...');
        }

        // Fetch Github repo songs
        fetch('https://api.github.com/repos/tomhumvlog-dotcom/xiaozhi-music/git/trees/main?recursive=1')
            .then(r=>r.json()).then(data => {
                const select = document.getElementById('github-song-select');
                select.innerHTML = '<option value="">-- Chọn bài hát --</option>';
                if(data && data.tree) {
                    data.tree.forEach(file => {
                        if(file.path.endsWith('.ogg') || file.path.endsWith('.opus')) {
                            const opt = document.createElement('option');
                            opt.value = `https://raw.githubusercontent.com/tomhumvlog-dotcom/xiaozhi-music/main/${file.path}`;
                            opt.textContent = file.path;
                            select.appendChild(opt);
                        }
                    });
                }
            }).catch(e => {
                document.getElementById('github-song-select').innerHTML = '<option value="">Lỗi tải danh sách</option>';
            });

        function playAudioPrompt() {
            const url = prompt("Nhập link nhạc OGG/Opus (Ví dụ: https://.../nhac.ogg):");
            if(url) { fetch('/api/play', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ url: url }) }); showToast('Đang tải nhạc OGG...'); }
        }
        function stopAudio() { fetch('/api/stop_audio', { method: 'POST' }); showToast('Đã dừng âm thanh.'); }

        function sendChat() {
            const input = document.getElementById('chat-input');
            const text = input.value.trim();
            if (!text) return;
            fetch('/api/chat_text', { 
                method: 'POST', 
                headers: { 'Content-Type': 'application/json' }, 
                body: JSON.stringify({ text: text }) 
            }).then(() => {
                input.value = '';
                showToast('Đã gửi tin nhắn cho XiaoZhi.');
            }).catch(() => showToast('Lỗi gửi tin nhắn', 'error'));
        }

        function setEmotion(val) { fetch('/api/emotion', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ emotion: val }) }); showToast('Đã đổi cảm xúc.'); }
        function setDisplayMode(val) { fetch('/api/display_mode', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ mode: val }) }); showToast('Đã đổi chế độ màn hình.'); }
        function controlChassis(action) {
            const duration = parseInt(document.getElementById('chassis-duration').value || '1000', 10);
            authFetch('/api/chassis', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ action: action, duration_ms: duration })
            }).then(r => {
                if (r.status === 401) { showToast('Sai hoặc thiếu Auth Token', 'error'); return null; }
                return r.json();
            }).then(d => {
                if (!d) return;
                if (d.status === 'ok') {
                    showToast('Đã gửi lệnh xe: ' + action);
                } else {
                    showToast('Board hiện tại không hỗ trợ điều khiển xe', 'error');
                }
            }).catch(() => showToast('Lỗi gửi lệnh điều khiển xe', 'error'));
        }
        function triggerReboot() {
            if(confirm("Khởi động lại mạch XiaoZhi?")) {
                authFetch('/api/reboot', { method: 'POST' }).then(r => {
                    if (r.status === 401) showToast('Sai hoặc thiếu Auth Token', 'error');
                    else showToast('Robot đang khởi động lại!');
                });
            }
        }

        // --- SCHEDULE LOGIC ---
        let currentSchedules = [];

        function loadSchedules() {
            fetch('/api/schedule').then(r => r.json()).then(data => {
                currentSchedules = data || [];
                renderSchedules();
            }).catch(e => console.error(e));
        }

        function renderSchedules() {
            const list = document.getElementById('schedule-list');
            list.innerHTML = '';
            if(currentSchedules.length === 0) {
                list.innerHTML = '<div class="text-gray-500 py-4 text-center border border-dashed border-gray-700 rounded-lg">Chưa có lịch nhắc nhở nào.</div>';
                return;
            }
            
            currentSchedules.forEach(item => {
                const d = new Date(item.scheduled_at * 1000);
                const timeStr = d.toLocaleString('vi-VN');
                const div = document.createElement('div');
                div.className = 'flex justify-between items-center bg-gray-800 p-4 rounded-lg mb-2 border border-gray-700';
                div.innerHTML = `
                    <div>
                        <div class="text-white font-medium">${item.title}</div>
                        <div class="text-sm text-brand-400 mt-1"><i class="fa-regular fa-clock mr-1"></i> ${timeStr}</div>
                    </div>
                    <button onclick="deleteSchedule(${item.id})" class="text-red-400 hover:text-red-300 p-2"><i class="fa-solid fa-trash"></i></button>
                `;
                list.appendChild(div);
            });
        }

        function addSchedule() {
            const title = document.getElementById('sched-title').value;
            const timeVal = document.getElementById('sched-time').value;
            if(!title || !timeVal) {
                showToast('Vui lòng nhập nội dung và chọn thời gian', 'error');
                return;
            }
            
            const timestamp = Math.floor(new Date(timeVal).getTime() / 1000);
            const newItem = {
                id: Math.floor(Math.random() * 1000000),
                title: title,
                scheduled_at: timestamp,
                repeat: "once",
                notified: false
            };
            
            currentSchedules.push(newItem);
            saveSchedules();
        }

        function deleteSchedule(id) {
            currentSchedules = currentSchedules.filter(item => item.id !== id);
            saveSchedules();
        }

        // --- WIFI LOGIC ---
        function loadWifiList() {
            fetch('/api/wifi').then(r => r.json()).then(data => {
                const list = document.getElementById('wifi-list');
                list.innerHTML = '';
                if(!data || data.length === 0) {
                    list.innerHTML = '<div class="text-gray-500 py-4 text-center border border-dashed border-gray-700 rounded-lg">Chưa có WiFi nào được lưu.</div>';
                    return;
                }
                data.forEach((item, index) => {
                    const idx = (typeof item.index === 'number') ? item.index : index;
                    const div = document.createElement('div');
                    div.className = 'flex justify-between items-center bg-gray-800 p-3 rounded-lg border border-gray-700 gap-2';
                    const name = document.createElement('div');
                    name.className = 'text-white font-medium truncate';
                    name.textContent = item.ssid || '';
                    const actions = document.createElement('div');
                    actions.className = 'flex items-center gap-2 shrink-0';
                    const selBtn = document.createElement('button');
                    selBtn.className = 'text-xs px-2.5 py-1.5 rounded bg-brand-600/20 text-brand-400 border border-brand-500/30 hover:bg-brand-600/30';
                    selBtn.textContent = idx === 0 ? 'Ưu tiên #1' : 'Kết nối';
                    selBtn.onclick = () => selectWifi(idx);
                    const delBtn = document.createElement('button');
                    delBtn.className = 'text-xs px-2.5 py-1.5 rounded bg-red-600/20 text-red-300 border border-red-500/30 hover:bg-red-600/30';
                    delBtn.textContent = 'Xóa';
                    delBtn.onclick = () => deleteWifi(idx);
                    actions.appendChild(selBtn);
                    actions.appendChild(delBtn);
                    div.appendChild(name);
                    div.appendChild(actions);
                    list.appendChild(div);
                });
            }).catch(e => console.error(e));
        }

        function saveWifi() {
            const ssid = document.getElementById('wifi-ssid').value.trim();
            const pass = document.getElementById('wifi-pass').value.trim();
            if(!ssid) { showToast('Vui lòng nhập SSID', 'error'); return; }
            
            authFetch('/api/wifi', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ ssid: ssid, password: pass })
            }).then(r => r.status === 401 ? (showToast('Sai hoặc thiếu Auth Token', 'error'), null) : r.json()).then(d => {
                if(d && d.status === 'ok') {
                    showToast('Đã lưu WiFi thành công! Bấm Kết nối để chuyển mạng.');
                    document.getElementById('wifi-ssid').value = '';
                    document.getElementById('wifi-pass').value = '';
                    loadWifiList();
                }
            }).catch(e => showToast('Lỗi lưu WiFi', 'error'));
        }

        function selectWifi(index) {
            if(!confirm('Chuyển sang Wi-Fi này và khởi động lại thiết bị?')) return;
            authFetch('/api/wifi', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ action: 'select', index })
            }).then(r => r.status === 401 ? (showToast('Sai hoặc thiếu Auth Token', 'error'), null) : r.json()).then(d => {
                if(!d) return;
                if(d.status === 'ok') showToast('Đang khởi động lại để kết nối Wi-Fi đã chọn...');
                else showToast(d.message || 'Không chuyển được Wi-Fi', 'error');
            }).catch(() => showToast('Lỗi chuyển Wi-Fi', 'error'));
        }

        function deleteWifi(index) {
            if(!confirm('Xóa mạng Wi-Fi đã lưu này?')) return;
            authFetch('/api/wifi', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ action: 'delete', index })
            }).then(r => r.status === 401 ? (showToast('Sai hoặc thiếu Auth Token', 'error'), null) : r.json()).then(d => {
                if(!d) return;
                if(d.status === 'ok') { showToast('Đã xóa Wi-Fi'); loadWifiList(); }
                else showToast(d.message || 'Không xóa được Wi-Fi', 'error');
            }).catch(() => showToast('Lỗi xóa Wi-Fi', 'error'));
        }

        function enterWifiConfigAp() {
            if(!confirm('Mở hotspot Xiaozhi-XXXX để cấu hình Wi-Fi hoặc điều khiển Offline (port 8080)?')) return;
            authFetch('/api/wifi', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ action: 'config_mode' })
            }).then(r => {
                if (r.status === 401) showToast('Sai hoặc thiếu Auth Token', 'error');
                else showToast('Đang chuyển sang chế độ AP...');
            }).catch(() => showToast('Lỗi chuyển chế độ AP', 'error'));
        }

        function scanWifi() {
            showToast('Đang quét WiFi, vui lòng chờ...');
            const select = document.getElementById('wifi-scan-results');
            select.classList.remove('hidden');
            select.innerHTML = '<option value="">Đang quét...</option>';
            fetch('/api/wifi_scan').then(r => r.json()).then(data => {
                select.innerHTML = '<option value="">Chọn WiFi quét được...</option>';
                if(data && data.length > 0) {
                    data.sort((a,b) => b.rssi - a.rssi).forEach(ap => {
                        if(ap.ssid) {
                            const opt = document.createElement('option');
                            opt.value = ap.ssid;
                            opt.textContent = `${ap.ssid} (${ap.rssi}dBm)`;
                            select.appendChild(opt);
                        }
                    });
                } else {
                    select.innerHTML = '<option value="">Không tìm thấy WiFi</option>';
                }
            }).catch(e => {
                select.innerHTML = '<option value="">Lỗi quét WiFi</option>';
            });
        }

        function saveSchedules() {
            fetch('/api/schedule', {
                method: 'POST',
                body: JSON.stringify(currentSchedules)
            }).then(r => r.json()).then(d => {
                if(d.status === 'ok') {
                    showToast('Đã cập nhật lịch biểu');
                    renderSchedules();
                    document.getElementById('sched-title').value = '';
                    document.getElementById('sched-time').value = '';
                }
            }).catch(e => {
                showToast('Lỗi lưu lịch', 'error');
            });
        }

        function loadMqttConfig() {
            fetch('/api/mqtt').then(r => r.json()).then(d => {
                const badge = document.getElementById('mqtt-status-badge');
                const errBox = document.getElementById('mqtt-error-box');
                if (d.supported === false) {
                    badge.className = 'text-xs px-3 py-1 rounded-full bg-gray-800 text-gray-400 border border-gray-700';
                    badge.innerText = 'Không hỗ trợ trên board này';
                    return;
                }
                document.getElementById('mqtt-enabled').checked = !!d.enabled;
                document.getElementById('mqtt-host').value = d.host || 'broker.emqx.io';
                document.getElementById('mqtt-port').value = d.port || 1883;
                document.getElementById('mqtt-tls').checked = !!d.use_tls;
                document.getElementById('mqtt-prefix').value = d.prefix || '';
                document.getElementById('mqtt-client-id').value = d.client_id || '';
                document.getElementById('mqtt-user').value = d.username || '';
                document.getElementById('mqtt-pass').value = '';
                document.getElementById('mqtt-pass').placeholder = d.has_password ? '•••••• (đã lưu, để trống để giữ)' : 'Để trống nếu không dùng';
                document.getElementById('mqtt-clear-pass').checked = false;
                document.getElementById('mqtt-token').value = '';
                document.getElementById('mqtt-token').placeholder = d.has_auth_token ? '•••••• (đã lưu, để trống để giữ)' : 'Để trống nếu không dùng';
                document.getElementById('mqtt-clear-token').checked = false;
                const warnBox = document.getElementById('mqtt-sec-warn');
                const warnings = [];
                if (!d.use_tls) warnings.push('Chưa bật TLS/SSL (dữ liệu đi dạng plaintext).');
                if (!d.username && !d.has_auth_token) warnings.push('Chưa có Username và chưa đặt Auth Token — người biết Topic Prefix có thể gửi lệnh.');
                if (warnings.length) {
                    warnBox.classList.remove('hidden');
                    warnBox.textContent = 'Cảnh báo bảo mật: ' + warnings.join(' ');
                } else {
                    warnBox.classList.add('hidden');
                    warnBox.textContent = '';
                }
                document.getElementById('mqtt-topic-cmd').innerText = d.cmd_topic || '-';
                document.getElementById('mqtt-topic-state').innerText = d.state_topic || '-';
                document.getElementById('mqtt-topic-ack').innerText = d.ack_topic || '-';
                document.getElementById('mqtt-topic-status').innerText = d.status_topic || '-';

                if (!d.enabled) {
                    badge.className = 'text-xs px-3 py-1 rounded-full bg-gray-800 text-gray-400 border border-gray-700';
                    badge.innerText = 'Đã tắt';
                } else if (d.connected) {
                    badge.className = 'text-xs px-3 py-1 rounded-full bg-green-400/10 text-green-400 border border-green-500/30';
                    badge.innerText = 'Đã kết nối';
                } else {
                    badge.className = 'text-xs px-3 py-1 rounded-full bg-amber-400/10 text-amber-400 border border-amber-500/30';
                    badge.innerText = 'Chưa kết nối';
                }

                if (d.last_error) {
                    errBox.classList.remove('hidden');
                    errBox.innerText = 'Lỗi gần nhất: ' + d.last_error;
                } else {
                    errBox.classList.add('hidden');
                    errBox.innerText = '';
                }
            }).catch(() => showToast('Lỗi tải cấu hình MQTT', 'error'));
        }

        function applyMqttPreset(preset) {
            if (preset === 'emqx_cloud') {
                document.getElementById('mqtt-host').value = '';
                document.getElementById('mqtt-host').placeholder = 'xxxxxxxx.emqxsl.com';
                document.getElementById('mqtt-port').value = 8883;
                document.getElementById('mqtt-tls').checked = true;
            } else if (preset === 'emqx_public_tls') {
                document.getElementById('mqtt-host').value = 'broker.emqx.io';
                document.getElementById('mqtt-port').value = 8883;
                document.getElementById('mqtt-tls').checked = true;
            } else if (preset === 'emqx_public_tcp') {
                document.getElementById('mqtt-host').value = 'broker.emqx.io';
                document.getElementById('mqtt-port').value = 1883;
                document.getElementById('mqtt-tls').checked = false;
            }
        }

        function generateRandomPrefix() {
            const bytes = new Uint8Array(6);
            if (window.crypto && window.crypto.getRandomValues) {
                window.crypto.getRandomValues(bytes);
            } else {
                for (let i = 0; i < bytes.length; i++) bytes[i] = Math.floor(Math.random() * 256);
            }
            const hex = Array.from(bytes).map(b => b.toString(16).padStart(2, '0')).join('');
            document.getElementById('mqtt-prefix').value = 'xz/' + hex;
        }

        function copyShareConfigJson() {
            const host = document.getElementById('mqtt-host').value.trim();
            const port = parseInt(document.getElementById('mqtt-port').value || '8883', 10);
            const useTls = document.getElementById('mqtt-tls').checked || port === 8883;
            const prefix = document.getElementById('mqtt-prefix').value.trim();
            const username = document.getElementById('mqtt-user').value.trim();
            const wsUrl = host ? `${useTls ? 'wss' : 'ws'}://${host}:${useTls ? 8084 : 8083}/mqtt` : '';
            const obj = { version: 1, name: 'XiaoZhi', broker_host: host, mqtt_port: port, ws_url: wsUrl, prefix, username, use_tls: useTls };
            const json = JSON.stringify(obj, null, 2);
            if (navigator.clipboard && navigator.clipboard.writeText) {
                navigator.clipboard.writeText(json).then(() => showToast('Đã copy Config JSON (không gồm mật khẩu/token)')).catch(() => prompt('Copy Config JSON:', json));
            } else {
                prompt('Copy Config JSON:', json);
            }
        }

        function saveMqtt() {
            const payload = {
                enabled: document.getElementById('mqtt-enabled').checked,
                host: document.getElementById('mqtt-host').value.trim(),
                port: parseInt(document.getElementById('mqtt-port').value || '1883', 10),
                use_tls: document.getElementById('mqtt-tls').checked,
                prefix: document.getElementById('mqtt-prefix').value.trim(),
                client_id: document.getElementById('mqtt-client-id').value.trim(),
                username: document.getElementById('mqtt-user').value.trim(),
                password: document.getElementById('mqtt-pass').value,
                clear_password: document.getElementById('mqtt-clear-pass').checked,
                auth_token: document.getElementById('mqtt-token').value,
                clear_auth_token: document.getElementById('mqtt-clear-token').checked
            };
            if (payload.enabled && !payload.host) {
                showToast('Vui lòng nhập MQTT Broker Host', 'error');
                return;
            }
            authFetch('/api/mqtt', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(payload)
            }).then(r => r.status === 401 ? (showToast('Sai hoặc thiếu Auth Token', 'error'), null) : r.json()).then(d => {
                if (!d) return;
                if (d.status === 'ok') {
                    if (payload.clear_auth_token) setLocalAuthToken('');
                    else if (payload.auth_token) setLocalAuthToken(payload.auth_token);
                    showToast('Đã lưu cấu hình MQTT, đang kết nối lại...');
                    setTimeout(loadMqttConfig, 1500);
                } else {
                    showToast(d.message || 'Cấu hình MQTT không hợp lệ', 'error');
                }
            }).catch(() => showToast('Lỗi lưu cấu hình MQTT', 'error'));
        }
        
        setInterval(updateState, 3000);
        updateState();
    </script>
</body>
</html>
)rawliteral";

esp_err_t WebServer::RootGetHandler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::StateGetHandler(httpd_req_t *req) {
    auto& app = Application::GetInstance();
    auto codec = Board::GetInstance().GetAudioCodec();
    
    const char* state_str = "Chưa rõ";
    switch(app.GetDeviceState()) {
        case kDeviceStateIdle: state_str = "Sẵn sàng (Nghỉ)"; break;
        case kDeviceStateListening: state_str = "Đang nghe..."; break;
        case kDeviceStateSpeaking: state_str = "Đang nói..."; break;
        case kDeviceStateNotifying: state_str = "Đang phát thông báo/nhạc"; break;
        case kDeviceStateStarting: state_str = "Khởi động"; break;
        case kDeviceStateWifiConfiguring: state_str = "Cấu hình WiFi"; break;
        default: state_str = "Bận..."; break;
    }

    char response[128];
    snprintf(response, sizeof(response), "{\"state\":\"%s\", \"volume\":%d}", state_str, codec->output_volume());
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, response, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::InfoGetHandler(httpd_req_t *req) {
    auto& board = Board::GetInstance();
    int battery_level = -1;
    bool charging = false, discharging = false;
    board.GetBatteryLevel(battery_level, charging, discharging);
    
    uint32_t free_ram = esp_get_free_heap_size();
    uint32_t uptime = esp_timer_get_time() / 1000000;


    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip_info;
    char ip_str[16] = "0.0.0.0";
    if (netif && esp_netif_get_ip_info(netif, &ip_info) == ESP_OK) {
        snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ip_info.ip));
    }

    char response[128];
    snprintf(response, sizeof(response), "{\"battery\":%d, \"free_ram\":%lu, \"uptime\":%lu, \"ip\":\"%s\"}", 
             battery_level, free_ram, uptime, ip_str);
             
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, response, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::VolumePostHandler(httpd_req_t *req) {
    char buf[100];
    int ret, remaining = req->content_len;
    if (remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *vol = cJSON_GetObjectItem(root, "volume");
        if (cJSON_IsNumber(vol)) {
            Board::GetInstance().GetAudioCodec()->SetOutputVolume(vol->valueint);
        }
        cJSON_Delete(root);
    }
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::ChatTogglePostHandler(httpd_req_t *req) {
    Application::GetInstance().ToggleChatState();
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::ChatTextPostHandler(httpd_req_t *req) {
    char buf[1024];
    int ret, remaining = req->content_len;
    if (remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *text = cJSON_GetObjectItem(root, "text");
        if (cJSON_IsString(text) && strlen(text->valuestring) > 0) {
            Application::GetInstance().ChatText(std::string(text->valuestring));
        }
        cJSON_Delete(root);
    }
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::PlayAudioPostHandler(httpd_req_t *req) {
    char buf[256];
    int ret, remaining = req->content_len;
    if (remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *url = cJSON_GetObjectItem(root, "url");
        if (cJSON_IsString(url)) {
            Application::GetInstance().StartNotification(url->valuestring, {});
        }
        cJSON_Delete(root);
    }
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::StopAudioPostHandler(httpd_req_t *req) {
    Application::GetInstance().StopNotification();
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::EmotionPostHandler(httpd_req_t *req) {
    char buf[128];
    int ret, remaining = req->content_len;
    if (remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *emotion = cJSON_GetObjectItem(root, "emotion");
        if (cJSON_IsString(emotion)) {
            Application::GetInstance().Schedule([em = std::string(emotion->valuestring)]() {
                Board::GetInstance().GetDisplay()->SetEmotion(em.c_str());
            });
        }
        cJSON_Delete(root);
    }
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::DisplayModePostHandler(httpd_req_t *req) {
    char buf[128];
    int ret, remaining = req->content_len;
    if (remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *mode = cJSON_GetObjectItem(root, "mode");
        if (cJSON_IsString(mode)) {
            Application::GetInstance().Schedule([m = std::string(mode->valuestring)]() {
                auto display = Board::GetInstance().GetDisplay();
                auto oled = static_cast<OledDisplay*>(display);
                if (oled) {
                    oled->SetEmotionMode(m, 4000);
                }
            });
        }
        cJSON_Delete(root);
    }
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

static void ScheduleRebootAfterUs(uint64_t delay_us);

bool WebServer::VerifyAuthToken(httpd_req_t *req) {
    Settings settings("remote_mqtt", false);
    std::string expected = settings.GetString("auth_token", "");
    if (expected.empty()) {
        return true;
    }
    char provided[80] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Auth-Token", provided, sizeof(provided)) != ESP_OK) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_send(req, "{\"status\":\"error\",\"message\":\"Unauthorized\"}",
                        HTTPD_RESP_USE_STRLEN);
        return false;
    }
    std::string actual(provided);
    const size_t max_len = expected.size() > actual.size() ? expected.size() : actual.size();
    unsigned char diff = static_cast<unsigned char>(expected.size() ^ actual.size());
    for (size_t i = 0; i < max_len; ++i) {
        unsigned char ca = i < expected.size() ? static_cast<unsigned char>(expected[i]) : 0;
        unsigned char cb = i < actual.size() ? static_cast<unsigned char>(actual[i]) : 0;
        diff |= static_cast<unsigned char>(ca ^ cb);
    }
    if (diff != 0) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_send(req, "{\"status\":\"error\",\"message\":\"Unauthorized\"}",
                        HTTPD_RESP_USE_STRLEN);
        return false;
    }
    return true;
}

esp_err_t WebServer::RebootPostHandler(httpd_req_t *req) {
    if (!VerifyAuthToken(req)) return ESP_OK;
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_send(req, "{\"status\":\"rebooting\"}", HTTPD_RESP_USE_STRLEN);
    ScheduleRebootAfterUs(300ULL * 1000ULL);
    return ESP_OK;
}

esp_err_t WebServer::ScheduleGetHandler(httpd_req_t *req) {
    Settings settings("schedule");
    std::string items = settings.GetString("items", "[]");
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, items.c_str(), HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::SchedulePostHandler(httpd_req_t *req) {
    if (req->content_len >= 2048) {
        return httpd_resp_send_500(req);
    }
    
    char *buf = (char *)malloc(2048);
    if (!buf) {
        return httpd_resp_send_500(req);
    }
    
    int ret = httpd_req_recv(req, buf, req->content_len);
    if (ret <= 0) {
        free(buf);
        return httpd_resp_send_500(req);
    }
    buf[ret] = '\0';
    
    cJSON *arr = cJSON_Parse(buf);
    if (!arr || !cJSON_IsArray(arr)) {
        if(arr) cJSON_Delete(arr);
        free(buf);
        return httpd_resp_send_500(req);
    }
    cJSON_Delete(arr);
    
    Settings settings("schedule", true);
    settings.SetString("items", buf);
    free(buf);
    
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::WifiGetHandler(httpd_req_t *req) {
    auto& manager = SsidManager::GetInstance();
    auto list = manager.GetSsidList();
    
    cJSON *arr = cJSON_CreateArray();
    for(size_t i = 0; i < list.size(); ++i) {
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddNumberToObject(obj, "index", static_cast<double>(i));
        cJSON_AddStringToObject(obj, "ssid", list[i].ssid.c_str());
        cJSON_AddItemToArray(arr, obj);
    }
    
    char* json_str = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    esp_err_t ret = httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
    free(json_str);
    return ret;
}

// Reboot shortly after the HTTP response has been flushed, without blocking the main loop.
static void ScheduleRebootAfterUs(uint64_t delay_us) {
    static esp_timer_handle_t timer = nullptr;
    if (timer == nullptr) {
        esp_timer_create_args_t args = {
            .callback = [](void*) {
                Application::GetInstance().Schedule([]() { Application::GetInstance().Reboot(); });
            },
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "web_reboot",
            .skip_unhandled_events = true,
        };
        if (esp_timer_create(&args, &timer) != ESP_OK) {
            timer = nullptr;
            return;
        }
    }
    esp_timer_stop(timer);
    esp_timer_start_once(timer, delay_us);
}

esp_err_t WebServer::WifiPostHandler(httpd_req_t *req) {
    if (!VerifyAuthToken(req)) return ESP_OK;
    if (req->content_len >= 1024) return httpd_resp_send_500(req);
    
    char buf[1024];
    int ret = httpd_req_recv(req, buf, req->content_len);
    if (ret <= 0) return httpd_resp_send_500(req);
    buf[ret] = '\0';
    
    cJSON *root = cJSON_Parse(buf);
    bool ok = true;
    const char* msg = "";
    if (root) {
        cJSON *action_json = cJSON_GetObjectItem(root, "action");
        if (cJSON_IsString(action_json) && action_json->valuestring) {
            std::string action = action_json->valuestring;
            auto& manager = SsidManager::GetInstance();
            auto list = manager.GetSsidList();
            if (action == "select" || action == "delete") {
                cJSON *idx_json = cJSON_GetObjectItem(root, "index");
                int idx = cJSON_IsNumber(idx_json) ? idx_json->valueint : -1;
                if (idx >= 0 && idx < static_cast<int>(list.size())) {
                    if (action == "select") {
                        manager.SetDefaultSsid(idx);
                        ScheduleRebootAfterUs(500ULL * 1000ULL);
                    } else {
                        manager.RemoveSsid(idx);
                    }
                } else {
                    ok = false;
                    msg = "Invalid Wi-Fi index";
                }
            } else if (action == "config_mode") {
                Board::GetInstance().RequestWifiConfigMode();
            } else {
                ok = false;
                msg = "Unknown Wi-Fi action";
            }
        } else {
            cJSON *ssid_json = cJSON_GetObjectItem(root, "ssid");
            cJSON *pass_json = cJSON_GetObjectItem(root, "password");
            if (cJSON_IsString(ssid_json) && ssid_json->valuestring &&
                ssid_json->valuestring[0] != '\0') {
                std::string pass =
                    (cJSON_IsString(pass_json) && pass_json->valuestring) ? pass_json->valuestring
                                                                          : "";
                SsidManager::GetInstance().AddSsid(ssid_json->valuestring, pass);
            } else {
                ok = false;
                msg = "Missing ssid";
            }
        }
        cJSON_Delete(root);
    } else {
        ok = false;
        msg = "Invalid JSON";
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    if (ok) {
        return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
    }
    char err_buf[96];
    snprintf(err_buf, sizeof(err_buf), "{\"status\":\"error\",\"message\":\"%s\"}", msg);
    return httpd_resp_send(req, err_buf, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::WifiScanGetHandler(httpd_req_t *req) {
    wifi_scan_config_t scan_config = {};
    scan_config.show_hidden = false;
    scan_config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    
    esp_err_t ret = esp_wifi_scan_start(&scan_config, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi scan start failed: %s", esp_err_to_name(ret));
        return httpd_resp_send_500(req);
    }
    
    uint16_t ap_count = 0;
    esp_wifi_scan_get_ap_num(&ap_count);
    
    cJSON *arr = cJSON_CreateArray();
    if (ap_count > 0) {
        if (ap_count > 20) ap_count = 20;
        wifi_ap_record_t* ap_info = new wifi_ap_record_t[ap_count];
        if (esp_wifi_scan_get_ap_records(&ap_count, ap_info) == ESP_OK) {
            for (int i = 0; i < ap_count; i++) {
                cJSON *obj = cJSON_CreateObject();
                cJSON_AddStringToObject(obj, "ssid", (char*)ap_info[i].ssid);
                cJSON_AddNumberToObject(obj, "rssi", ap_info[i].rssi);
                cJSON_AddItemToArray(arr, obj);
            }
        }
        delete[] ap_info;
    }
    
    char* json_str = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    esp_err_t res = httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
    free(json_str);
    return res;
}

esp_err_t WebServer::ChatHistoryGetHandler(httpd_req_t *req) {
    auto& app = Application::GetInstance();
    const auto& history = app.GetChatHistory();
    
    cJSON *arr = cJSON_CreateArray();
    for (const auto& msg : history) {
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddStringToObject(obj, "role", msg.first.c_str());
        cJSON_AddStringToObject(obj, "content", msg.second.c_str());
        cJSON_AddItemToArray(arr, obj);
    }
    
    char* json_str = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    esp_err_t ret = httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
    free(json_str);
    return ret;
}

esp_err_t WebServer::ChassisPostHandler(httpd_req_t *req) {
    if (!VerifyAuthToken(req)) return ESP_OK;
    char buf[128];
    int ret, remaining = req->content_len;
    if (remaining <= 0 || remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    bool ok = false;
    cJSON *root = cJSON_Parse(buf);
    if (root) {
        cJSON *action = cJSON_GetObjectItem(root, "action");
        cJSON *duration = cJSON_GetObjectItem(root, "duration_ms");
        int duration_ms = cJSON_IsNumber(duration) ? duration->valueint : 1000;
        if (cJSON_IsString(action)) {
            ok = Board::GetInstance().ControlChassis(action->valuestring, duration_ms);
        }
        cJSON_Delete(root);
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, ok ? "{\"status\":\"ok\"}" : "{\"status\":\"unsupported\"}",
                           HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::ControlPostHandler(httpd_req_t *req) {
    if (!VerifyAuthToken(req)) return ESP_OK;
    char buf[256];
    int ret, remaining = req->content_len;
    if (remaining <= 0 || remaining >= sizeof(buf)) return ESP_FAIL;
    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    char response[128] = "{\"status\":\"ok\"}";
    cJSON *cmd_json = cJSON_GetObjectItem(root, "cmd");
    if (cJSON_IsString(cmd_json)) {
        const char *cmd = cmd_json->valuestring;
        auto& board = Board::GetInstance();

        if (strcmp(cmd, "move") == 0) {
            cJSON *x_json = cJSON_GetObjectItem(root, "x");
            cJSON *y_json = cJSON_GetObjectItem(root, "y");
            int x = cJSON_IsNumber(x_json) ? x_json->valueint : 0;
            int y = cJSON_IsNumber(y_json) ? y_json->valueint : 0;

            const char *action = "stop";
            int abs_x = x < 0 ? -x : x;
            int abs_y = y < 0 ? -y : y;
            if (abs_x >= 15 || abs_y >= 15) {
                if (abs_y >= abs_x) {
                    action = (y > 0) ? "forward" : "backward";
                } else {
                    action = (x < 0) ? "left" : "right";
                }
            }
            board.ControlChassis(action, strcmp(action, "stop") == 0 ? 0 : 300);
        } else if (strcmp(cmd, "stop") == 0) {
            board.ControlChassis("stop", 0);
        } else if (strcmp(cmd, "light") == 0) {
            cJSON *on_json = cJSON_GetObjectItem(root, "on");
            bool on = cJSON_IsBool(on_json) ? cJSON_IsTrue(on_json) : false;
            board.ControlLight(on);
        } else if (strcmp(cmd, "horn") == 0) {
            Application::GetInstance().Schedule([]() {
                Application::GetInstance().PlaySound(Lang::Sounds::OGG_EXCLAMATION);
            });
        } else if (strcmp(cmd, "ping") == 0) {
            int battery = 100;
            bool charging = false, discharging = false;
            if (!board.GetBatteryLevel(battery, charging, discharging) || battery < 0) {
                battery = 100;
            }
            snprintf(response, sizeof(response),
                     "{\"status\":\"ok\",\"battery\":%d,\"light_on\":%s,\"speed\":0}",
                     battery, board.IsLightOn() ? "true" : "false");
        }
    }
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, response, HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::MqttGetHandler(httpd_req_t *req) {
    std::string status = Board::GetInstance().GetRemoteMqttStatusJson();
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, status.c_str(), HTTPD_RESP_USE_STRLEN);
}

esp_err_t WebServer::MqttPostHandler(httpd_req_t *req) {
    if (!VerifyAuthToken(req)) return ESP_OK;
    if (req->content_len <= 0 || req->content_len >= 1024) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid content length");
    }

    char buf[1024];
    int received = 0;
    while (received < req->content_len) {
        int ret = httpd_req_recv(req, buf + received, req->content_len - received);
        if (ret <= 0) {
            return httpd_resp_send_500(req);
        }
        received += ret;
    }
    buf[received] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    cJSON *enabled_json = cJSON_GetObjectItem(root, "enabled");
    cJSON *host_json = cJSON_GetObjectItem(root, "host");
    cJSON *port_json = cJSON_GetObjectItem(root, "port");
    cJSON *tls_json = cJSON_GetObjectItem(root, "use_tls");
    cJSON *prefix_json = cJSON_GetObjectItem(root, "prefix");
    cJSON *client_id_json = cJSON_GetObjectItem(root, "client_id");
    cJSON *user_json = cJSON_GetObjectItem(root, "username");
    cJSON *pass_json = cJSON_GetObjectItem(root, "password");
    cJSON *clear_pass_json = cJSON_GetObjectItem(root, "clear_password");
    cJSON *token_json = cJSON_GetObjectItem(root, "auth_token");
    cJSON *clear_token_json = cJSON_GetObjectItem(root, "clear_auth_token");

    bool enabled = cJSON_IsBool(enabled_json) ? cJSON_IsTrue(enabled_json) : true;
    std::string host = (cJSON_IsString(host_json) && host_json->valuestring) ? host_json->valuestring : "";
    int port = cJSON_IsNumber(port_json) ? port_json->valueint : 1883;
    bool use_tls = cJSON_IsBool(tls_json) ? cJSON_IsTrue(tls_json) : (port == 8883);

    if (port < 1 || port > 65535 || host.size() > 128 || (enabled && host.empty())) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        return httpd_resp_send(req, "{\"status\":\"error\",\"message\":\"Invalid host or port\"}",
                               HTTPD_RESP_USE_STRLEN);
    }

    {
        Settings settings("remote_mqtt", true);
        settings.SetBool("enabled", enabled);
        settings.SetString("host", host);
        settings.SetInt("port", port);
        settings.SetBool("use_tls", use_tls);

        if (cJSON_IsString(user_json) && user_json->valuestring) {
            std::string user(user_json->valuestring);
            if (user.size() > 64) user.resize(64);
            settings.SetString("username", user);
        }

        if (cJSON_IsBool(clear_pass_json) && cJSON_IsTrue(clear_pass_json)) {
            settings.EraseKey("password");
        } else if (cJSON_IsString(pass_json) && pass_json->valuestring &&
                   pass_json->valuestring[0] != '\0') {
            std::string pass(pass_json->valuestring);
            if (pass.size() > 64) pass.resize(64);
            settings.SetString("password", pass);
        }

        if (cJSON_IsBool(clear_token_json) && cJSON_IsTrue(clear_token_json)) {
            settings.EraseKey("auth_token");
        } else if (cJSON_IsString(token_json) && token_json->valuestring &&
                   token_json->valuestring[0] != '\0') {
            std::string token(token_json->valuestring);
            if (token.size() > 64) token.resize(64);
            settings.SetString("auth_token", token);
        }

        if (cJSON_IsString(prefix_json) && prefix_json->valuestring) {
            std::string prefix(prefix_json->valuestring);
            while (!prefix.empty() && (prefix.front() == '/' || prefix.front() == ' ')) {
                prefix.erase(prefix.begin());
            }
            while (!prefix.empty() && (prefix.back() == '/' || prefix.back() == ' ')) {
                prefix.pop_back();
            }
            if (prefix.size() > 64) prefix.resize(64);
            if (prefix.empty()) {
                settings.EraseKey("prefix");
            } else {
                settings.SetString("prefix", prefix);
            }
        }

        if (cJSON_IsString(client_id_json) && client_id_json->valuestring) {
            std::string cid(client_id_json->valuestring);
            if (cid.size() > 64) cid.resize(64);
            if (cid.empty()) {
                settings.EraseKey("client_id");
            } else {
                settings.SetString("client_id", cid);
            }
        }
    }

    cJSON_Delete(root);
    Board::GetInstance().ReloadRemoteMqtt();

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_send(req, "{\"status\":\"ok\"}", HTTPD_RESP_USE_STRLEN);
}

uint16_t WebServer::GetPort() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_port_;
}

void WebServer::RestartOnPort(uint16_t port) {
    std::lock_guard<std::mutex> lock(mutex_);
    StopLocked();
    StartLocked(port);
}

void WebServer::Start(uint16_t port) {
    std::lock_guard<std::mutex> lock(mutex_);
    StartLocked(port);
}

void WebServer::StartLocked(uint16_t port) {
    if (server_ != nullptr) {
        if (current_port_ == port) {
            return;
        }
        StopLocked();
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = port;
    config.ctrl_port = (port == 80) ? 32768 : static_cast<uint16_t>(32768 + (port % 1000));
    config.max_uri_handlers = 28;
    config.lru_purge_enable = true;
    current_port_ = port;
    
    ESP_LOGI(TAG, "Starting web server on port: '%d'", config.server_port);
    if (httpd_start(&server_, &config) == ESP_OK) {
        httpd_uri_t uri_root = { .uri = "/", .method = HTTP_GET, .handler = RootGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_root);

        httpd_uri_t uri_state = { .uri = "/api/state", .method = HTTP_GET, .handler = StateGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_state);
        
        httpd_uri_t uri_info = { .uri = "/api/info", .method = HTTP_GET, .handler = InfoGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_info);

        httpd_uri_t uri_vol = { .uri = "/api/volume", .method = HTTP_POST, .handler = VolumePostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_vol);

        httpd_uri_t uri_chat = { .uri = "/api/chat", .method = HTTP_POST, .handler = ChatTogglePostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_chat);

        httpd_uri_t uri_chat_text = { .uri = "/api/chat_text", .method = HTTP_POST, .handler = ChatTextPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_chat_text);

        httpd_uri_t uri_play = { .uri = "/api/play", .method = HTTP_POST, .handler = PlayAudioPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_play);
        
        httpd_uri_t uri_stop = { .uri = "/api/stop_audio", .method = HTTP_POST, .handler = StopAudioPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_stop);

        httpd_uri_t uri_chat_history = { .uri = "/api/chat_history", .method = HTTP_GET, .handler = ChatHistoryGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_chat_history);
        
        httpd_uri_t uri_emotion = { .uri = "/api/emotion", .method = HTTP_POST, .handler = EmotionPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_emotion);

        httpd_uri_t uri_display_mode = { .uri = "/api/display_mode", .method = HTTP_POST, .handler = DisplayModePostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_display_mode);
        
        httpd_uri_t uri_reboot = { .uri = "/api/reboot", .method = HTTP_POST, .handler = RebootPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_reboot);

        httpd_uri_t uri_sched_get = { .uri = "/api/schedule", .method = HTTP_GET, .handler = ScheduleGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_sched_get);

        httpd_uri_t uri_sched_post = { .uri = "/api/schedule", .method = HTTP_POST, .handler = SchedulePostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_sched_post);

        httpd_uri_t uri_wifi_get = { .uri = "/api/wifi", .method = HTTP_GET, .handler = WifiGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_wifi_get);

        httpd_uri_t uri_wifi_post = { .uri = "/api/wifi", .method = HTTP_POST, .handler = WifiPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_wifi_post);

        httpd_uri_t uri_wifi_scan = { .uri = "/api/wifi_scan", .method = HTTP_GET, .handler = WifiScanGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_wifi_scan);

        httpd_uri_t uri_chassis = { .uri = "/api/chassis", .method = HTTP_POST, .handler = ChassisPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_chassis);

        httpd_uri_t uri_api_control = { .uri = "/api/control", .method = HTTP_POST, .handler = ControlPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_api_control);

        httpd_uri_t uri_control = { .uri = "/control", .method = HTTP_POST, .handler = ControlPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_control);

        httpd_uri_t uri_mqtt_get = { .uri = "/api/mqtt", .method = HTTP_GET, .handler = MqttGetHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_mqtt_get);

        httpd_uri_t uri_mqtt_post = { .uri = "/api/mqtt", .method = HTTP_POST, .handler = MqttPostHandler, .user_ctx = NULL };
        httpd_register_uri_handler(server_, &uri_mqtt_post);
    } else {
        ESP_LOGE(TAG, "Error starting server!");
    }
}

void WebServer::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    StopLocked();
}

void WebServer::StopLocked() {
    if (server_ != nullptr) {
        httpd_stop(server_);
        server_ = nullptr;
    }
}

WebServer::~WebServer() {
    Stop();
}
