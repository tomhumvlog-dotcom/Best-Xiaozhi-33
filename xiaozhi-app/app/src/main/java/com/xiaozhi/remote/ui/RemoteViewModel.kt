package com.xiaozhi.remote.ui

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.xiaozhi.remote.data.ConfigStore
import com.xiaozhi.remote.data.MqttConfig
import com.xiaozhi.remote.data.MusicTrack
import com.xiaozhi.remote.data.RemoteTab
import com.xiaozhi.remote.network.GithubMusicRepository
import com.xiaozhi.remote.network.ToastEvent
import com.xiaozhi.remote.network.XiaozhiMqttManager
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch

class RemoteViewModel(application: Application) : AndroidViewModel(application) {
    private val configStore = ConfigStore(application)
    private val mqttManager = XiaozhiMqttManager()
    private val musicRepository = GithubMusicRepository()

    val brokerState = mqttManager.brokerState
    val deviceState = mqttManager.deviceState
    val telemetry = mqttManager.telemetry
    val chatHistory = mqttManager.chatHistory
    val schedules = mqttManager.schedules
    val savedWifiSsids = mqttManager.savedWifiSsids
    val scannedWifiNetworks = mqttManager.scannedWifiNetworks
    val logs = mqttManager.logs

    private val _config = MutableStateFlow(configStore.load())
    val config: StateFlow<MqttConfig> = _config.asStateFlow()

    private val _selectedTab = MutableStateFlow(RemoteTab.DRIVE)
    val selectedTab: StateFlow<RemoteTab> = _selectedTab.asStateFlow()

    private val _chassisDurationMs = MutableStateFlow(1000)
    val chassisDurationMs: StateFlow<Int> = _chassisDurationMs.asStateFlow()

    private val _volumeValue = MutableStateFlow(50)
    val volumeValue: StateFlow<Int> = _volumeValue.asStateFlow()

    private val _lampBlinkMs = MutableStateFlow(500)
    val lampBlinkMs: StateFlow<Int> = _lampBlinkMs.asStateFlow()

    private val _githubTracks = MutableStateFlow<List<MusicTrack>>(emptyList())
    val githubTracks: StateFlow<List<MusicTrack>> = _githubTracks.asStateFlow()

    private val _isLoadingTracks = MutableStateFlow(false)
    val isLoadingTracks: StateFlow<Boolean> = _isLoadingTracks.asStateFlow()

    private val _tracksError = MutableStateFlow<String?>(null)
    val tracksError: StateFlow<String?> = _tracksError.asStateFlow()

    private val _showConfigDialog = MutableStateFlow(false)
    val showConfigDialog: StateFlow<Boolean> = _showConfigDialog.asStateFlow()

    private val _localToastEvents = MutableSharedFlow<ToastEvent>(extraBufferCapacity = 16)
    val toastEvents: SharedFlow<ToastEvent> = _localToastEvents.asSharedFlow()

    init {
        viewModelScope.launch {
            mqttManager.toastEvents.collect { _localToastEvents.emit(it) }
        }
        viewModelScope.launch {
            mqttManager.telemetry.collect { telem ->
                _volumeValue.value = telem.volume.coerceIn(0, 100)
                if (telem.lightBlinkMs in 100..5000) {
                    _lampBlinkMs.value = telem.lightBlinkMs
                }
            }
        }
        loadGithubTracks()
        if (_config.value.prefix.isNotEmpty()) {
            mqttManager.connect(_config.value)
        }
    }

    fun selectTab(tab: RemoteTab) {
        _selectedTab.value = tab
        if (brokerState.value == com.xiaozhi.remote.data.BrokerConnectionState.CONNECTED) {
            when (tab) {
                RemoteTab.CHAT -> mqttManager.sendCommand("chat_history", silent = true)
                RemoteTab.SCHEDULE -> mqttManager.sendCommand("schedule_list", silent = true)
                RemoteTab.SYSTEM -> mqttManager.sendCommand("wifi_list", silent = true)
                else -> Unit
            }
        }
    }

    fun openConfigDialog() {
        _showConfigDialog.value = true
    }

    fun closeConfigDialog() {
        _showConfigDialog.value = false
    }

    fun quickConnect(prefixInput: String) {
        val cleanPrefix = ConfigStore.normalizePrefix(prefixInput)
        if (cleanPrefix.isEmpty()) {
            showToast("Vui lòng nhập Topic Prefix (vd: xiaozhi/a1b2c3)", isError = true)
            return
        }
        val updated = _config.value.copy(prefix = cleanPrefix)
        _config.value = updated
        configStore.save(updated)
        mqttManager.connect(updated)
    }

    fun saveConfigAndConnect(newConfig: MqttConfig) {
        val cleanBroker = ConfigStore.normalizeBrokerUrl(newConfig.brokerUrl)
        val cleanPrefix = ConfigStore.normalizePrefix(newConfig.prefix)
        if (cleanBroker.isEmpty() || cleanPrefix.isEmpty()) {
            showToast("Cần nhập Broker URL và Topic Prefix", isError = true)
            return
        }
        val normalized = newConfig.copy(
            brokerUrl = cleanBroker,
            prefix = cleanPrefix,
            username = newConfig.username.trim()
        )
        _config.value = normalized
        configStore.save(normalized)
        _showConfigDialog.value = false
        mqttManager.connect(normalized)
    }

    fun disconnectMqtt() {
        mqttManager.disconnect()
        _showConfigDialog.value = false
    }

    fun setChassisDuration(ms: Int) {
        _chassisDurationMs.value = ms
    }

    fun sendChassis(action: String) {
        val duration = if (action == "stop") 0 else _chassisDurationMs.value
        val ok = mqttManager.sendCommand(
            "chassis",
            mapOf("action" to action, "duration_ms" to duration)
        )
        if (ok) {
            showToast("Đã gửi lệnh: $action")
        }
    }

    fun sendMoveJoystick(x: Int, y: Int, silent: Boolean = true) {
        mqttManager.sendCommand(
            "move",
            mapOf("x" to x.coerceIn(-100, 100), "y" to y.coerceIn(-100, 100), "duration_ms" to 350),
            silent = silent
        )
    }

    fun setLampBlinkMs(ms: Int) {
        _lampBlinkMs.value = ms.coerceIn(100, 5000)
    }

    fun setLight(on: Boolean) {
        val params = if (on) mapOf("on" to true, "blink_ms" to _lampBlinkMs.value) else mapOf("on" to false)
        if (mqttManager.sendCommand("light", params)) {
            showToast(if (on) "Đã bật đèn nhấp nháy (${_lampBlinkMs.value}ms)" else "Đã tắt đèn")
        }
    }

    fun triggerHorn() {
        if (mqttManager.sendCommand("horn")) {
            showToast("Đã bấm còi")
        }
    }

    fun toggleChatMic() {
        if (mqttManager.sendCommand("chat_toggle")) {
            showToast("Đã gửi lệnh đánh thức Mic")
        }
    }

    fun stopAudio() {
        if (mqttManager.sendCommand("stop_audio")) {
            showToast("Đã dừng phát âm thanh")
        }
    }

    fun refreshState() {
        mqttManager.sendCommand("ping")
    }

    fun updateVolumePreview(vol: Int) {
        _volumeValue.value = vol.coerceIn(0, 100)
    }

    fun commitVolume(vol: Int) {
        val clamped = vol.coerceIn(0, 100)
        _volumeValue.value = clamped
        if (mqttManager.sendCommand("volume", mapOf("volume" to clamped))) {
            showToast("Âm lượng: $clamped%")
        }
    }

    fun loadChatHistory() {
        mqttManager.sendCommand("chat_history")
    }

    fun sendChatText(text: String): Boolean {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return false
        val ok = mqttManager.sendCommand("chat_text", mapOf("text" to trimmed))
        if (ok) {
            showToast("Đã gửi tin nhắn")
        }
        return ok
    }

    fun setDisplayMode(mode: String, intervalMs: Int = 4000) {
        val params = if (mode == "animated") {
            mapOf("mode" to mode, "interval_ms" to intervalMs)
        } else {
            mapOf("mode" to mode)
        }
        if (mqttManager.sendCommand("display_mode", params)) {
            showToast("Chế độ OLED: $mode")
        }
    }

    fun setEmotion(emotion: String) {
        if (mqttManager.sendCommand("emotion", mapOf("emotion" to emotion))) {
            showToast("Cảm xúc: $emotion")
        }
    }

    fun playAudioUrl(url: String) {
        val trimmed = url.trim()
        if (!trimmed.startsWith("http://") && !trimmed.startsWith("https://")) {
            showToast("Nhập URL hợp lệ (http:// hoặc https://)", isError = true)
            return
        }
        if (mqttManager.sendCommand("play", mapOf("url" to trimmed))) {
            showToast("Đang phát nhạc...")
        }
    }

    fun loadGithubTracks() {
        viewModelScope.launch {
            _isLoadingTracks.value = true
            _tracksError.value = null
            musicRepository.fetchTracks()
                .onSuccess { _githubTracks.value = it }
                .onFailure { _tracksError.value = it.message ?: "Không tải được danh sách" }
            _isLoadingTracks.value = false
        }
    }

    fun loadSchedules() {
        mqttManager.sendCommand("schedule_list")
    }

    fun addSchedule(title: String, formattedTime: String, repeat: String): Boolean {
        val trimmedTitle = title.trim()
        if (trimmedTitle.isEmpty() || formattedTime.length != 16) {
            showToast("Nhập nội dung và chọn ngày giờ hợp lệ", isError = true)
            return false
        }
        return mqttManager.sendCommand(
            "schedule_add",
            mapOf("title" to trimmedTitle, "time" to formattedTime, "repeat" to repeat)
        )
    }

    fun deleteSchedule(scheduleId: Int) {
        mqttManager.sendCommand("schedule_delete", mapOf("schedule_id" to scheduleId))
    }

    fun loadWifiList() {
        mqttManager.sendCommand("wifi_list")
    }

    fun scanWifi() {
        mqttManager.sendCommand("wifi_scan")
    }

    fun addWifi(ssid: String, password: String): Boolean {
        val trimmed = ssid.trim()
        if (trimmed.isEmpty()) {
            showToast("Vui lòng nhập SSID Wi-Fi", isError = true)
            return false
        }
        return mqttManager.sendCommand("wifi_add", mapOf("ssid" to trimmed, "password" to password))
    }

    fun selectWifi(index: Int) {
        mqttManager.sendCommand("wifi_select", mapOf("index" to index))
    }

    fun deleteWifi(index: Int) {
        mqttManager.sendCommand("wifi_delete", mapOf("index" to index))
    }

    fun enterWifiConfigMode() {
        mqttManager.sendCommand("wifi_config_mode")
    }

    fun rebootDevice() {
        if (mqttManager.sendCommand("reboot")) {
            showToast("Đang khởi động lại XiaoZhi...")
        }
    }

    fun clearLogs() {
        mqttManager.clearLogs()
    }

    private fun showToast(message: String, isError: Boolean = false) {
        _localToastEvents.tryEmit(ToastEvent(message = message, isError = isError))
    }

    override fun onCleared() {
        super.onCleared()
        mqttManager.release()
    }
}
