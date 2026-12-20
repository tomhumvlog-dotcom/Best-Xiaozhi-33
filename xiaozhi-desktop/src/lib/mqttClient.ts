import mqtt, { type MqttClient } from 'mqtt'
import type { AppConfig } from './protocol'

export function createDesktopMqttClient(config: AppConfig): MqttClient {
  const randomSuffix = Math.random().toString(16).slice(2, 8)
  return mqtt.connect(config.broker.trim(), {
    clientId: `xiaozhi-desktop-${randomSuffix}`,
    clean: true,
    reconnectPeriod: 4000,
    connectTimeout: 10000,
    ...(config.username.trim() ? { username: config.username.trim() } : {}),
    ...(config.password ? { password: config.password } : {}),
  })
}

export function buildCommandPayload(
  command: Record<string, unknown>,
  authToken: string,
): string {
  const trimmedToken = authToken.trim()
  return JSON.stringify({
    id: Date.now().toString(36),
    ...(trimmedToken ? { token: trimmedToken } : {}),
    ...command,
  })
}
