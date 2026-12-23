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
    val password: String = ""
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
    BrokerPreset("EMQX Public (TLS 8883 - Khuyên dùng)", "ssl://broker.emqx.io:8883"),
    BrokerPreset("EMQX Public (TCP 1883 - Nhanh nhất)", "tcp://broker.emqx.io:1883"),
    BrokerPreset("EMQX Public (WSS 8084 - Giống Web)", "wss://broker.emqx.io:8084/mqtt"),
    BrokerPreset("EMQX Public (WS 8083)", "ws://broker.emqx.io:8083/mqtt"),
    BrokerPreset("HiveMQ Public (TLS 8883)", "ssl://broker.hivemq.com:8883"),
    BrokerPreset("HiveMQ Public (WSS 8884)", "wss://broker.hivemq.com:8884/mqtt")
)

data class RobotTelemetry(
    val stateCode: String = "",
    val stateVi: String = "--",
    val battery: Int = -1,
    val charging: Boolean = false,
    val ip: String = "--",
    val distanceCm: Int = -1,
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

    val distanceLabel: String
        get() = if (distanceCm > 0) "$distanceCm cm" else "--"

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
