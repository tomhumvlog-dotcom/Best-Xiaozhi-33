package com.xiaozhi.remote.data

import android.content.Context

class ConfigStore(context: Context) {
    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun load(): MqttConfig {
        val broker = prefs.getString(KEY_BROKER, MqttConfig.DEFAULT_BROKER_URL)
            ?.trim()
            ?.ifEmpty { MqttConfig.DEFAULT_BROKER_URL }
            ?: MqttConfig.DEFAULT_BROKER_URL
        val prefix = normalizePrefix(prefs.getString(KEY_PREFIX, "") ?: "")
        val username = prefs.getString(KEY_USERNAME, "") ?: ""
        val password = prefs.getString(KEY_PASSWORD, "") ?: ""
        return MqttConfig(
            brokerUrl = broker,
            prefix = prefix,
            username = username,
            password = password
        )
    }

    fun save(config: MqttConfig) {
        prefs.edit()
            .putString(KEY_BROKER, config.brokerUrl.trim())
            .putString(KEY_PREFIX, normalizePrefix(config.prefix))
            .putString(KEY_USERNAME, config.username.trim())
            .putString(KEY_PASSWORD, config.password)
            .apply()
    }

    companion object {
        private const val PREFS_NAME = "xiaozhi_remote_mqtt_prefs"
        private const val KEY_BROKER = "broker_url"
        private const val KEY_PREFIX = "topic_prefix"
        private const val KEY_USERNAME = "username"
        private const val KEY_PASSWORD = "password"

        fun normalizePrefix(raw: String): String {
            return raw.trim().trim('/').trim()
        }

        fun normalizeBrokerUrl(raw: String): String {
            val trimmed = raw.trim()
            return when {
                trimmed.startsWith("mqtts://", ignoreCase = true) ->
                    "ssl://" + trimmed.substring(8)
                trimmed.startsWith("mqtt://", ignoreCase = true) ->
                    "tcp://" + trimmed.substring(7)
                else -> trimmed
            }
        }
    }
}
