package com.xiaozhi.remote.network

import com.xiaozhi.remote.data.BrokerConnectionState
import com.xiaozhi.remote.data.ChatMessage
import com.xiaozhi.remote.data.ConfigStore
import com.xiaozhi.remote.data.DeviceOnlineState
import com.xiaozhi.remote.data.LogEntry
import com.xiaozhi.remote.data.LogLevel
import com.xiaozhi.remote.data.MqttConfig
import com.xiaozhi.remote.data.RobotTelemetry
import com.xiaozhi.remote.data.SavedWifiItem
import com.xiaozhi.remote.data.ScannedWifiItem
import com.xiaozhi.remote.data.ScheduleItem
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import org.eclipse.paho.client.mqttv3.IMqttActionListener
import org.eclipse.paho.client.mqttv3.IMqttDeliveryToken
import org.eclipse.paho.client.mqttv3.IMqttToken
import org.eclipse.paho.client.mqttv3.MqttAsyncClient
import org.eclipse.paho.client.mqttv3.MqttCallbackExtended
import org.eclipse.paho.client.mqttv3.MqttConnectOptions
import org.eclipse.paho.client.mqttv3.MqttMessage
import org.eclipse.paho.client.mqttv3.persist.MemoryPersistence
import org.json.JSONArray
import org.json.JSONObject
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID

data class ToastEvent(
    val message: String,
    val isError: Boolean = false
)

class XiaozhiMqttManager {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val timeFormat = SimpleDateFormat("HH:mm:ss", Locale.getDefault())
    private val scheduleDateFormat = SimpleDateFormat("dd/MM/yyyy HH:mm", Locale.getDefault())
    private val lock = Any()

    private var client: MqttAsyncClient? = null
    private var activeConfig: MqttConfig = MqttConfig()
    private var sessionToken: Long = 0L

    private val _brokerState = MutableStateFlow(BrokerConnectionState.DISCONNECTED)
    val brokerState: StateFlow<BrokerConnectionState> = _brokerState.asStateFlow()

    private val _deviceState = MutableStateFlow(DeviceOnlineState.UNKNOWN)
    val deviceState: StateFlow<DeviceOnlineState> = _deviceState.asStateFlow()

    private val _telemetry = MutableStateFlow(RobotTelemetry())
    val telemetry: StateFlow<RobotTelemetry> = _telemetry.asStateFlow()

    private val _chatHistory = MutableStateFlow<List<ChatMessage>>(emptyList())
    val chatHistory: StateFlow<List<ChatMessage>> = _chatHistory.asStateFlow()

    private val _schedules = MutableStateFlow<List<ScheduleItem>>(emptyList())
    val schedules: StateFlow<List<ScheduleItem>> = _schedules.asStateFlow()

    private val _savedWifiSsids = MutableStateFlow<List<SavedWifiItem>?>(null)
    val savedWifiSsids: StateFlow<List<SavedWifiItem>?> = _savedWifiSsids.asStateFlow()

    private val _scannedWifiNetworks = MutableStateFlow<List<ScannedWifiItem>>(emptyList())
    val scannedWifiNetworks: StateFlow<List<ScannedWifiItem>> = _scannedWifiNetworks.asStateFlow()

    private val _logs = MutableStateFlow<List<LogEntry>>(emptyList())
    val logs: StateFlow<List<LogEntry>> = _logs.asStateFlow()

    private val _toastEvents = MutableSharedFlow<ToastEvent>(extraBufferCapacity = 16)
    val toastEvents: SharedFlow<ToastEvent> = _toastEvents.asSharedFlow()

    fun connect(config: MqttConfig) {
        val normalizedPrefix = ConfigStore.normalizePrefix(config.prefix)
        val normalizedBroker = ConfigStore.normalizeBrokerUrl(config.brokerUrl)
        if (normalizedPrefix.isEmpty() || normalizedBroker.isEmpty()) {
            emitToast("Cần nhập Broker URL và Topic Prefix", isError = true)
            return
        }

        val cleanConfig = config.copy(
            brokerUrl = normalizedBroker,
            prefix = normalizedPrefix
        )

        scope.launch {
            val currentSession: Long
            synchronized(lock) {
                sessionToken += 1
                currentSession = sessionToken
                closeClientLocked()
                activeConfig = cleanConfig
            }

            _brokerState.value = BrokerConnectionState.CONNECTING
            _deviceState.value = DeviceOnlineState.UNKNOWN
            appendLog("Connecting to ${cleanConfig.brokerUrl} (${cleanConfig.prefix})...", LogLevel.INFO)

            try {
                val clientId = "xiaozhi-android-" + UUID.randomUUID().toString().take(8)
                val mqttClient = MqttAsyncClient(cleanConfig.brokerUrl, clientId, MemoryPersistence())

                mqttClient.setCallback(object : MqttCallbackExtended {
                    override fun connectComplete(reconnect: Boolean, serverURI: String?) {
                        if (!isCurrentSession(currentSession)) return
                        _brokerState.value = BrokerConnectionState.CONNECTED
                        appendLog(
                            if (reconnect) "Reconnected to MQTT broker" else "Connected to MQTT broker",
                            LogLevel.ACK_OK
                        )
                        subscribeTopics(mqttClient, cleanConfig.prefix, currentSession)
                    }

                    override fun connectionLost(cause: Throwable?) {
                        if (!isCurrentSession(currentSession)) return
                        _brokerState.value = BrokerConnectionState.RECONNECTING
                        appendLog(
                            "Disconnected: ${cause?.message ?: "Connection lost"}",
                            LogLevel.ERROR
                        )
                    }

                    override fun messageArrived(topic: String?, message: MqttMessage?) {
                        if (!isCurrentSession(currentSession) || topic == null || message == null) return
                        val payload = String(message.payload, Charsets.UTF_8)
                        handleMessage(cleanConfig.prefix, topic, payload)
                    }

                    override fun deliveryComplete(token: IMqttDeliveryToken?) = Unit
                })

                synchronized(lock) {
                    if (!isCurrentSession(currentSession)) {
                        runCatching { mqttClient.close() }
                        return@launch
                    }
                    client = mqttClient
                }

                val options = MqttConnectOptions().apply {
                    isCleanSession = true
                    isAutomaticReconnect = true
                    connectionTimeout = 10
                    keepAliveInterval = 30
                    if (cleanConfig.username.isNotBlank()) {
                        userName = cleanConfig.username.trim()
                    }
                    if (cleanConfig.password.isNotEmpty()) {
                        password = cleanConfig.password.toCharArray()
                    }
                }

                mqttClient.connect(options, null, object : IMqttActionListener {
                    override fun onSuccess(asyncActionToken: IMqttToken?) = Unit

                    override fun onFailure(asyncActionToken: IMqttToken?, exception: Throwable?) {
                        if (!isCurrentSession(currentSession)) return
                        _brokerState.value = BrokerConnectionState.DISCONNECTED
                        val reason = exception?.message ?: "Không kết nối được MQTT"
                        appendLog("Connect error: $reason", LogLevel.ERROR)
                        emitToast("Lỗi MQTT: $reason", isError = true)
                    }
                })
            } catch (e: Exception) {
                if (!isCurrentSession(currentSession)) return
                _brokerState.value = BrokerConnectionState.DISCONNECTED
                val reason = e.message ?: "URL Broker không hợp lệ"
                appendLog("Init error: $reason", LogLevel.ERROR)
                emitToast("Lỗi MQTT: $reason", isError = true)
            }
        }
    }

    fun disconnect() {
        scope.launch {
            synchronized(lock) {
                sessionToken += 1
                closeClientLocked()
            }
            _brokerState.value = BrokerConnectionState.DISCONNECTED
            _deviceState.value = DeviceOnlineState.UNKNOWN
            appendLog("Disconnected by user", LogLevel.INFO)
        }
    }

    fun sendCommand(
        cmd: String,
        params: Map<String, Any?> = emptyMap(),
        silent: Boolean = false
    ): Boolean {
        val currentClient: MqttAsyncClient?
        val prefix: String
        val authToken: String
        synchronized(lock) {
            currentClient = client
            prefix = activeConfig.prefix
            authToken = activeConfig.authToken.trim()
        }

        if (currentClient == null || _brokerState.value != BrokerConnectionState.CONNECTED || prefix.isEmpty()) {
            if (!silent) {
                emitToast("Chưa kết nối MQTT Broker", isError = true)
            }
            return false
        }

        val jsonObj = JSONObject().apply {
            put("id", System.currentTimeMillis().toString(36))
            if (authToken.isNotEmpty()) {
                put("token", authToken)
            }
            put("cmd", cmd)
            params.forEach { (key, value) ->
                if (value != null) {
                    put(key, value)
                }
            }
        }
        val payload = jsonObj.toString()

        return try {
            val message = MqttMessage(payload.toByteArray(Charsets.UTF_8)).apply {
                qos = 0
                isRetained = false
            }
            currentClient.publish("$prefix/cmd", message)
            appendLog("CMD -> $cmd $params", LogLevel.TX)
            true
        } catch (e: Exception) {
            appendLog("Publish error: ${e.message}", LogLevel.ERROR)
            if (!silent) {
                emitToast("Gửi lệnh thất bại: ${e.message}", isError = true)
            }
            false
        }
    }

    fun clearLogs() {
        _logs.value = emptyList()
    }

    fun release() {
        synchronized(lock) {
            sessionToken += 1
            closeClientLocked()
        }
    }

    private fun subscribeTopics(mqttClient: MqttAsyncClient, prefix: String, session: Long) {
        try {
            mqttClient.subscribe(
                arrayOf("$prefix/status", "$prefix/state", "$prefix/ack"),
                intArrayOf(1, 0, 0),
                null,
                object : IMqttActionListener {
                    override fun onSuccess(asyncActionToken: IMqttToken?) {
                        if (!isCurrentSession(session)) return
                        sendCommand("ping", silent = true)
                    }

                    override fun onFailure(asyncActionToken: IMqttToken?, exception: Throwable?) {
                        if (!isCurrentSession(session)) return
                        appendLog("Subscribe error: ${exception?.message}", LogLevel.ERROR)
                    }
                }
            )
        } catch (e: Exception) {
            appendLog("Subscribe error: ${e.message}", LogLevel.ERROR)
        }
    }

    private fun handleMessage(prefix: String, topic: String, payload: String) {
        if (topic == "$prefix/status") {
            val online = payload.trim() == "online"
            _deviceState.value = if (online) DeviceOnlineState.ONLINE else DeviceOnlineState.OFFLINE
            appendLog("STATUS: ${payload.trim()}", LogLevel.STATUS)
            return
        }

        try {
            val json = JSONObject(payload)
            when (topic) {
                "$prefix/state" -> parseTelemetry(json)
                "$prefix/ack" -> {
                    val cmd = json.optString("cmd", "")
                    val ok = json.optString("status", "") == "ok"
                    appendLog(
                        "ACK [$cmd]: $payload",
                        if (ok) LogLevel.ACK_OK else LogLevel.ACK_ERR
                    )
                    handleAck(json)
                }
            }
        } catch (_: Exception) {
            appendLog("RAW ($topic): $payload", LogLevel.INFO)
        }
    }

    private fun parseTelemetry(json: JSONObject) {
        _deviceState.value = DeviceOnlineState.ONLINE
        val current = _telemetry.value
        _telemetry.value = RobotTelemetry(
            stateCode = json.optString("state", current.stateCode),
            stateVi = json.optString("state_vi", json.optString("state", current.stateVi)),
            battery = if (json.has("battery")) json.optInt("battery", current.battery) else current.battery,
            charging = json.optBoolean("charging", current.charging),
            ip = json.optString("ip", current.ip).ifEmpty { "--" },
            wifiSsid = if (json.has("wifi_ssid")) json.optString("wifi_ssid", "") else current.wifiSsid,
            lightOn = if (json.has("light_on")) json.optBoolean("light_on", false) else current.lightOn,
            lightBlinkMs = if (json.has("light_blink_ms")) json.optInt("light_blink_ms", 500).coerceIn(100, 5000) else current.lightBlinkMs,
            authRequired = if (json.has("auth_required")) json.optBoolean("auth_required", false) else current.authRequired,
            uptimeSec = if (json.has("uptime")) json.optLong("uptime", current.uptimeSec) else current.uptimeSec,
            freeRamBytes = if (json.has("free_ram")) json.optLong("free_ram", current.freeRamBytes) else current.freeRamBytes,
            volume = if (json.has("volume")) json.optInt("volume", current.volume).coerceIn(0, 100) else current.volume,
            displayMode = json.optString("display_mode", current.displayMode)
        )
    }

    private fun handleAck(ack: JSONObject) {
        val status = ack.optString("status", "")
        val cmd = ack.optString("cmd", "")
        val message = ack.optString("message", "")

        if (status != "ok") {
            emitToast(message.ifEmpty { "Lệnh thất bại ($cmd)" }, isError = true)
            return
        }

        when (cmd) {
            "ping", "get_state", "get_info", "state" -> {
                ack.optJSONObject("data")?.let { parseTelemetry(it) }
            }

            "chat_history" -> {
                val arr = ack.optJSONArray("data") ?: JSONArray()
                val items = buildList {
                    for (i in 0 until arr.length()) {
                        val obj = arr.optJSONObject(i) ?: continue
                        add(
                            ChatMessage(
                                role = obj.optString("role", "system"),
                                content = obj.optString("content", "")
                            )
                        )
                    }
                }
                _chatHistory.value = items
            }

            "schedule_list" -> {
                val arr = ack.optJSONArray("data") ?: JSONArray()
                val items = buildList {
                    for (i in 0 until arr.length()) {
                        val obj = arr.optJSONObject(i) ?: continue
                        val scheduledAt = obj.optLong("scheduled_at", 0L)
                        val rawTime = obj.optString("time", "")
                        val timeText = rawTime.ifEmpty {
                            if (scheduledAt > 0L) scheduleDateFormat.format(Date(scheduledAt * 1000L)) else ""
                        }
                        add(
                            ScheduleItem(
                                id = obj.optInt("id", 0),
                                title = obj.optString("title", ""),
                                time = timeText,
                                repeat = obj.optString("repeat", "once"),
                                scheduledAt = scheduledAt
                            )
                        )
                    }
                }
                _schedules.value = items
            }

            "schedule_add", "schedule_delete" -> {
                emitToast(message.ifEmpty { "Đã cập nhật lịch" })
                sendCommand("schedule_list", silent = true)
            }

            "wifi_list" -> {
                val arr = ack.optJSONArray("data") ?: JSONArray()
                val items = buildList {
                    for (i in 0 until arr.length()) {
                        val obj = arr.optJSONObject(i) ?: continue
                        val ssid = obj.optString("ssid", "")
                        if (ssid.isNotEmpty()) {
                            add(SavedWifiItem(index = obj.optInt("index", i), ssid = ssid))
                        }
                    }
                }
                _savedWifiSsids.value = items
            }

            "wifi_scan" -> {
                val arr = ack.optJSONArray("data") ?: JSONArray()
                val items = buildList {
                    for (i in 0 until arr.length()) {
                        val obj = arr.optJSONObject(i) ?: continue
                        val ssid = obj.optString("ssid", "")
                        if (ssid.isNotEmpty()) {
                            add(ScannedWifiItem(ssid = ssid, rssi = obj.optInt("rssi", -100)))
                        }
                    }
                }
                _scannedWifiNetworks.value = items
                emitToast("Tìm thấy ${items.size} mạng Wi-Fi")
            }

            "wifi_add", "wifi_delete" -> {
                emitToast(message.ifEmpty { "Đã cập nhật Wi-Fi" })
                sendCommand("wifi_list", silent = true)
            }

            "wifi_select", "wifi_config_mode" -> {
                emitToast(message.ifEmpty { "Thiết bị đang chuyển chế độ Wi-Fi" })
            }

            "chat_text" -> {
                scope.launch {
                    delay(1500)
                    sendCommand("chat_history", silent = true)
                }
            }
        }
    }

    private fun isCurrentSession(token: Long): Boolean {
        synchronized(lock) {
            return token == sessionToken
        }
    }

    private fun closeClientLocked() {
        val old = client
        client = null
        if (old != null) {
            runCatching {
                if (old.isConnected) {
                    old.disconnectForcibly(300, 300)
                }
            }
            runCatching { old.close(true) }
        }
    }

    private fun appendLog(message: String, level: LogLevel) {
        val entry = LogEntry(
            timestamp = timeFormat.format(Date()),
            message = message,
            level = level
        )
        _logs.value = (_logs.value + entry).takeLast(120)
    }

    private fun emitToast(message: String, isError: Boolean = false) {
        _toastEvents.tryEmit(ToastEvent(message = message, isError = isError))
    }
}
