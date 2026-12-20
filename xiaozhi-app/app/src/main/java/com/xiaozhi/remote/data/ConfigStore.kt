package com.xiaozhi.remote.data

import android.content.Context
import org.json.JSONObject
import java.net.URI
import java.security.SecureRandom

class ConfigStore(context: Context) {
    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun load(): MqttConfig {
        val broker = prefs.getString(KEY_BROKER, MqttConfig.DEFAULT_BROKER_URL)
            ?.trim()
            ?.ifEmpty { MqttConfig.DEFAULT_BROKER_URL }
            ?: MqttConfig.DEFAULT_BROKER_URL
        val prefix = normalizePrefix(prefs.getString(KEY_PREFIX, "") ?: "")
        val username = prefs.getString(KEY_USERNAME, "") ?: ""
        val rememberSecrets = prefs.getBoolean(KEY_REMEMBER_SECRETS, false)
        val password = if (rememberSecrets) prefs.getString(KEY_PASSWORD, "") ?: "" else ""
        val authToken = if (rememberSecrets) prefs.getString(KEY_AUTH_TOKEN, "") ?: "" else ""
        return MqttConfig(
            brokerUrl = broker,
            prefix = prefix,
            username = username,
            password = password,
            authToken = authToken,
            rememberSecrets = rememberSecrets
        )
    }

    fun save(config: MqttConfig) {
        prefs.edit()
            .putString(KEY_BROKER, config.brokerUrl.trim())
            .putString(KEY_PREFIX, normalizePrefix(config.prefix))
            .putString(KEY_USERNAME, config.username.trim())
            .putBoolean(KEY_REMEMBER_SECRETS, config.rememberSecrets)
            .putString(KEY_PASSWORD, if (config.rememberSecrets) config.password else "")
            .putString(KEY_AUTH_TOKEN, if (config.rememberSecrets) config.authToken else "")
            .apply()
    }

    companion object {
        private const val PREFS_NAME = "xiaozhi_remote_mqtt_prefs"
        private const val KEY_BROKER = "broker_url"
        private const val KEY_PREFIX = "topic_prefix"
        private const val KEY_USERNAME = "username"
        private const val KEY_PASSWORD = "password"
        private const val KEY_AUTH_TOKEN = "auth_token"
        private const val KEY_REMEMBER_SECRETS = "remember_secrets"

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

        fun generateRandomPrefix(): String {
            val bytes = ByteArray(6)
            SecureRandom().nextBytes(bytes)
            val hex = bytes.joinToString("") { "%02x".format(it) }
            return "xz/$hex"
        }

        fun exportShareConfigJson(config: MqttConfig): String {
            val normalized = normalizeBrokerUrl(config.brokerUrl)
            val uri = runCatching { URI(normalized) }.getOrNull()
            val useTls = isTlsBrokerUrl(normalized)
            val host = uri?.host ?: normalized
            val port = if (uri != null && uri.port > 0) uri.port else if (useTls) 8883 else 1883
            val wsUrl = if (normalized.startsWith("ws://", true) || normalized.startsWith("wss://", true)) {
                normalized
            } else {
                "${if (useTls) "wss" else "ws"}://$host:${if (useTls) 8084 else 8083}/mqtt"
            }
            return JSONObject().apply {
                put("version", 1)
                put("name", "XiaoZhi")
                put("broker_host", host)
                put("mqtt_port", port)
                put("ws_url", wsUrl)
                put("prefix", normalizePrefix(config.prefix))
                put("username", config.username.trim())
                put("use_tls", useTls)
            }.toString(2)
        }

        fun parseShareConfigJson(raw: String, current: MqttConfig): MqttConfig {
            val json = JSONObject(raw)
            val host = json.optString("broker_host", "").trim()
            val useTls = json.optBoolean("use_tls", true)
            val mqttPort = json.optInt("mqtt_port", if (useTls) 8883 else 1883)
            val wsUrl = json.optString("ws_url", "").trim()
            val brokerUrl = when {
                host.isNotEmpty() -> "${if (useTls) "ssl" else "tcp"}://$host:$mqttPort"
                wsUrl.isNotEmpty() -> wsUrl
                else -> current.brokerUrl
            }
            val prefix = if (json.has("prefix")) normalizePrefix(json.optString("prefix", "")) else current.prefix
            val username = if (json.has("username")) json.optString("username", "").trim() else current.username
            val token = json.optString("auth_token", "")
            return current.copy(
                brokerUrl = brokerUrl,
                prefix = prefix,
                username = username,
                authToken = if (token.isNotEmpty()) token else current.authToken
            )
        }
    }
}
