package com.xiaozhi.remote

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CalendarMonth
import androidx.compose.material.icons.filled.Chat
import androidx.compose.material.icons.filled.Gamepad
import androidx.compose.material.icons.filled.MusicNote
import androidx.compose.material.icons.filled.Terminal
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Snackbar
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.xiaozhi.remote.data.BrokerConnectionState
import com.xiaozhi.remote.data.RemoteTab
import com.xiaozhi.remote.data.getMqttSecurityWarnings
import com.xiaozhi.remote.ui.RemoteViewModel
import com.xiaozhi.remote.ui.components.AudioMusicTab
import com.xiaozhi.remote.ui.components.ChatEmotionTab
import com.xiaozhi.remote.ui.components.DriveTab
import com.xiaozhi.remote.ui.components.MqttSettingsDialog
import com.xiaozhi.remote.ui.components.QuickConnectBanner
import com.xiaozhi.remote.ui.components.RemoteHeader
import com.xiaozhi.remote.ui.components.ScheduleTab
import com.xiaozhi.remote.ui.components.SecurityWarningBanner
import com.xiaozhi.remote.ui.components.SystemLogTab
import com.xiaozhi.remote.ui.components.TelemetryGrid
import com.xiaozhi.remote.ui.theme.AppColors
import com.xiaozhi.remote.ui.theme.XiaoZhiRemoteTheme

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            XiaoZhiRemoteTheme {
                XiaoZhiRemoteScreen()
            }
        }
    }
}

@Composable
fun XiaoZhiRemoteScreen(viewModel: RemoteViewModel = viewModel()) {
    val config by viewModel.config.collectAsState()
    val brokerState by viewModel.brokerState.collectAsState()
    val deviceState by viewModel.deviceState.collectAsState()
    val telemetry by viewModel.telemetry.collectAsState()
    val chatHistory by viewModel.chatHistory.collectAsState()
    val schedules by viewModel.schedules.collectAsState()
    val savedWifiSsids by viewModel.savedWifiSsids.collectAsState()
    val scannedWifiNetworks by viewModel.scannedWifiNetworks.collectAsState()
    val logs by viewModel.logs.collectAsState()
    val selectedTab by viewModel.selectedTab.collectAsState()
    val chassisDurationMs by viewModel.chassisDurationMs.collectAsState()
    val volumeValue by viewModel.volumeValue.collectAsState()
    val lampBlinkMs by viewModel.lampBlinkMs.collectAsState()
    val githubTracks by viewModel.githubTracks.collectAsState()
    val isLoadingTracks by viewModel.isLoadingTracks.collectAsState()
    val tracksError by viewModel.tracksError.collectAsState()
    val showConfigDialog by viewModel.showConfigDialog.collectAsState()

    val snackbarHostState = remember { SnackbarHostState() }
    var lastToastIsError by remember { mutableStateOf(false) }

    LaunchedEffect(Unit) {
        viewModel.toastEvents.collect { event ->
            lastToastIsError = event.isError
            snackbarHostState.currentSnackbarData?.dismiss()
            snackbarHostState.showSnackbar(event.message)
        }
    }

    Scaffold(
        containerColor = AppColors.BgRoot,
        snackbarHost = {
            SnackbarHost(hostState = snackbarHostState) { data ->
                Snackbar(
                    snackbarData = data,
                    containerColor = AppColors.BgCard,
                    contentColor = if (lastToastIsError) AppColors.Red else Color.White,
                    shape = RoundedCornerShape(12.dp)
                )
            }
        },
        modifier = Modifier
            .fillMaxSize()
            .background(AppColors.BgRoot)
            .safeDrawingPadding()
    ) { innerPadding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(innerPadding)
        ) {
            RemoteHeader(
                prefix = config.prefix,
                brokerState = brokerState,
                deviceState = deviceState,
                onOpenSettings = viewModel::openConfigDialog
            )

            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .verticalScroll(rememberScrollState())
                    .padding(horizontal = 14.dp, vertical = 14.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                if (brokerState != BrokerConnectionState.CONNECTED) {
                    QuickConnectBanner(
                        initialPrefix = config.prefix,
                        onConnect = viewModel::quickConnect
                    )
                }

                val secWarnings = getMqttSecurityWarnings(config)
                if (secWarnings.isNotEmpty()) {
                    SecurityWarningBanner(
                        message = secWarnings.joinToString(" "),
                        onConfigure = viewModel::openConfigDialog
                    )
                }

                TelemetryGrid(telemetry = telemetry)

                TabBarRow(
                    selectedTab = selectedTab,
                    onSelectTab = viewModel::selectTab
                )

                when (selectedTab) {
                    RemoteTab.DRIVE -> DriveTab(
                        durationMs = chassisDurationMs,
                        volume = volumeValue,
                        blinkMs = lampBlinkMs,
                        lightOn = telemetry.lightOn,
                        onDurationChange = viewModel::setChassisDuration,
                        onBlinkMsChange = viewModel::setLampBlinkMs,
                        onChassis = viewModel::sendChassis,
                        onMoveJoystick = { x, y -> viewModel.sendMoveJoystick(x, y) },
                        onLight = viewModel::setLight,
                        onHorn = viewModel::triggerHorn,
                        onToggleMic = viewModel::toggleChatMic,
                        onStopAudio = viewModel::stopAudio,
                        onRefreshState = viewModel::refreshState,
                        onVolumePreview = viewModel::updateVolumePreview,
                        onVolumeCommit = viewModel::commitVolume
                    )

                    RemoteTab.CHAT -> ChatEmotionTab(
                        chatHistory = chatHistory,
                        currentDisplayMode = telemetry.displayMode,
                        onLoadHistory = viewModel::loadChatHistory,
                        onSendText = viewModel::sendChatText,
                        onDisplayMode = { mode -> viewModel.setDisplayMode(mode) },
                        onEmotion = viewModel::setEmotion
                    )

                    RemoteTab.AUDIO -> AudioMusicTab(
                        volume = volumeValue,
                        tracks = githubTracks,
                        isLoadingTracks = isLoadingTracks,
                        tracksError = tracksError,
                        onVolumePreview = viewModel::updateVolumePreview,
                        onVolumeCommit = viewModel::commitVolume,
                        onPlayUrl = viewModel::playAudioUrl,
                        onStopAudio = viewModel::stopAudio,
                        onRefreshTracks = viewModel::loadGithubTracks
                    )

                    RemoteTab.SCHEDULE -> ScheduleTab(
                        schedules = schedules,
                        onRefresh = viewModel::loadSchedules,
                        onAddSchedule = viewModel::addSchedule,
                        onDeleteSchedule = viewModel::deleteSchedule
                    )

                    RemoteTab.SYSTEM -> SystemLogTab(
                        savedWifiSsids = savedWifiSsids,
                        scannedWifiNetworks = scannedWifiNetworks,
                        logs = logs,
                        onLoadWifiList = viewModel::loadWifiList,
                        onScanWifi = viewModel::scanWifi,
                        onAddWifi = viewModel::addWifi,
                        onSelectWifi = viewModel::selectWifi,
                        onDeleteWifi = viewModel::deleteWifi,
                        onEnterConfigAp = viewModel::enterWifiConfigMode,
                        onReboot = viewModel::rebootDevice,
                        onClearLogs = viewModel::clearLogs
                    )
                }

                Spacer(modifier = Modifier.height(16.dp))
            }
        }
    }

    if (showConfigDialog) {
        MqttSettingsDialog(
            initialConfig = config,
            onDismiss = viewModel::closeConfigDialog,
            onSaveAndConnect = viewModel::saveConfigAndConnect,
            onDisconnect = viewModel::disconnectMqtt
        )
    }
}

@Composable
private fun TabBarRow(
    selectedTab: RemoteTab,
    onSelectTab: (RemoteTab) -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        RemoteTab.entries.forEach { tab ->
            val selected = tab == selectedTab
            val icon = when (tab) {
                RemoteTab.DRIVE -> Icons.Default.Gamepad
                RemoteTab.CHAT -> Icons.Default.Chat
                RemoteTab.AUDIO -> Icons.Default.MusicNote
                RemoteTab.SCHEDULE -> Icons.Default.CalendarMonth
                RemoteTab.SYSTEM -> Icons.Default.Terminal
            }
            OutlinedButton(
                onClick = { onSelectTab(tab) },
                colors = ButtonDefaults.outlinedButtonColors(
                    containerColor = if (selected) AppColors.Brand900.copy(alpha = 0.45f) else AppColors.BgCard,
                    contentColor = if (selected) AppColors.Brand400 else AppColors.TextMuted
                ),
                border = BorderStroke(
                    1.dp,
                    if (selected) AppColors.Brand400.copy(alpha = 0.45f) else AppColors.BorderSubtle
                ),
                shape = RoundedCornerShape(10.dp),
                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp)
            ) {
                Icon(icon, contentDescription = null, modifier = Modifier.size(16.dp))
                Spacer(modifier = Modifier.width(6.dp))
                Text(
                    text = tab.title,
                    fontSize = 13.sp,
                    fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Medium
                )
            }
        }
    }
}
