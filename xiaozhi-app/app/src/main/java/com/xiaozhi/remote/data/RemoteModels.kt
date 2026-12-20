package com.xiaozhi.remote.data

enum class BrokerConnectionState {
    DISCONNECTED,
    CONNECTING,
    RECONNECTING,
    CONNECTED
}

enum class DeviceOnlineState {
    UNKNOWN,
    ONLINE,
    OFFLINE
}

enum class RemoteTab(val title: String) {
    DRIVE("Điều khiển"),
    CHAT("Chat & Mắt"),
    AUDIO("Âm thanh"),
    SCHEDULE("Lịch biểu"),
    SYSTEM("Hệ thống")
}

enum class LogLevel {
    INFO,
    TX,
    ACK_OK,
    ACK_ERR,
    STATUS,
    ERROR
}

data class LogEntry(
    val timestamp: String,
    val message: String,
    val level: LogLevel = LogLevel.INFO
)

data class MqttConfig(
    val brokerUrl: String = DEFAULT_BROKER_URL,
    val prefix: String = "",
    val username: String = "",
    val password: String = "",
    val authToken: String = "",
    val rememberSecrets: Boolean = false
) {
    companion object {
        const val DEFAULT_BROKER_URL = "ssl://broker.emqx.io:8883"
    }
}

data class BrokerPreset(
    val label: String,
    val url: String
)

val BROKER_PRESETS = listOf(
    BrokerPreset("EMQX Cloud Serverless (TLS 8883 - Khuyên dùng)", ""),
    BrokerPreset("EMQX Public (TLS 8883 - Fallback, nên đặt Token)", "ssl://broker.emqx.io:8883"),
    BrokerPreset("EMQX Public (WSS 8084 - Giống Web/Desktop)", "wss://broker.emqx.io:8084/mqtt"),
    BrokerPreset("EMQX Public (TCP 1883 - Chỉ debug)", "tcp://broker.emqx.io:1883")
)

data class SavedWifiItem(
    val index: Int,
    val ssid: String
)

data class ScannedWifiItem(
    val ssid: String,
    val rssi: Int
)

data class RobotTelemetry(
    val stateCode: String = "",
    val stateVi: String = "--",
    val battery: Int = -1,
    val charging: Boolean = false,
    val ip: String = "--",
    val wifiSsid: String = "",
    val lightOn: Boolean = false,
    val lightBlinkMs: Int = 500,
    val authRequired: Boolean = false,
    val uptimeSec: Long = 0L,
    val freeRamBytes: Long = 0L,
    val volume: Int = 50,
    val displayMode: String = "default"
) {
    val batteryLabel: String
        get() = if (battery >= 0) {
            if (charging) "$battery% (Sạc)" else "$battery%"
        } else {
            "Cắm nguồn"
        }

    val lightLabel: String
        get() = if (lightOn) "Bật · ${lightBlinkMs}ms" else "Tắt"

    val ipWithWifiLabel: String
        get() = if (ip != "--" && wifiSsid.isNotEmpty()) "$ip ($wifiSsid)" else ip

    val uptimeRamLabel: String
        get() {
            if (uptimeSec <= 0L && freeRamBytes <= 0L) return "--"
            val hours = uptimeSec / 3600L
            val minutes = (uptimeSec % 3600L) / 60L
            val ramKb = if (freeRamBytes > 0L) " · ${freeRamBytes / 1024L}KB" else ""
            return "${hours}h ${minutes}m$ramKb"
        }
}

data class ChatMessage(
    val role: String,
    val content: String
)

data class ScheduleItem(
    val id: Int,
    val title: String,
    val time: String,
    val repeat: String,
    val scheduledAt: Long
)

data class MusicTrack(
    val path: String,
    val rawUrl: String
)

data class EmotionOption(
    val id: String,
    val emoji: String,
    val label: String
)

val EMOTION_OPTIONS = listOf(
    EmotionOption("neutral", "😐", "Bình thường"),
    EmotionOption("happy", "😄", "Vui vẻ"),
    EmotionOption("sad", "😢", "Buồn"),
    EmotionOption("angry", "😠", "Tức giận"),
    EmotionOption("sleepy", "😴", "Buồn ngủ"),
    EmotionOption("loving", "😍", "Yêu thích"),
    EmotionOption("surprised", "😲", "Ngạc nhiên"),
    EmotionOption("thinking", "🤔", "Suy nghĩ")
)

val DURATION_OPTIONS = listOf(
    300 to "0.3s",
    500 to "0.5s",
    1000 to "1s",
    2000 to "2s",
    5000 to "5s"
)

val REPEAT_OPTIONS = listOf(
    "once" to "Một lần",
    "daily" to "Hàng ngày",
    "weekly" to "Hàng tuần"
)

val BLINK_OPTIONS = listOf(
    250 to "250ms",
    500 to "500ms",
    1000 to "1000ms"
)

fun isTlsBrokerUrl(url: String): Boolean {
    val lower = url.trim().lowercase()
    return lower.startsWith("ssl://") || lower.startsWith("mqtts://") || lower.startsWith("wss://")
}

fun getMqttSecurityWarnings(config: MqttConfig): List<String> {
    val warnings = mutableListOf<String>()
    val lower = config.brokerUrl.trim().lowercase()
    if (lower.startsWith("tcp://") || lower.startsWith("mqtt://") || lower.startsWith("ws://")) {
        warnings.add("Chưa bật TLS/SSL.")
    }
    val isPublic = lower.contains("broker.emqx.io") || lower.contains("broker.hivemq.com")
    if (isPublic && config.username.isBlank() && config.authToken.isBlank()) {
        warnings.add("Đang dùng Public Broker không có Username/Token. Nên dùng EMQX Cloud Serverless hoặc đặt Prefix ngẫu nhiên + Auth Token.")
    }
    return warnings
}
