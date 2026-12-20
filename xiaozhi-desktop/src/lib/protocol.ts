export type AppConfig = {
  broker: string
  prefix: string
  username: string
  password: string
  authToken: string
  rememberSecrets: boolean
}

export type VisionConfig = {
  apiUrl: string
  apiKey: string
  lanUrl: string
  sendMode: 'tts_play' | 'chat_text'
  ttsVoice: string
  msgPrefix: string
  autoReplyRpc: boolean
}

export type Telemetry = {
  state_vi?: string
  state?: string
  battery?: number
  charging?: boolean
  ip?: string
  uptime?: number
  free_ram?: number
  volume?: number
  display_mode?: string
  light_on?: boolean
  light_blink_ms?: number
  wifi_ssid?: string
  auth_required?: boolean
}

export type ChatMessage = { role: string; content: string }
export type Schedule = { id: string | number; title?: string; time?: string; scheduled_at?: number; repeat?: string }
export type SavedWifi = { index: number; ssid: string }
export type ScannedWifi = { ssid: string; rssi: number }
export type Ack = { id?: string; cmd?: string; status?: string; message?: string; data?: unknown }

export type BrokerPreset = {
  id: string
  name: string
  url: string
  hint?: string
}

export type ShareConfigV1 = {
  version: 1
  name?: string
  broker_host?: string
  mqtt_port?: number
  ws_url?: string
  prefix?: string
  username?: string
  use_tls?: boolean
  auth_token?: string
}

export const CONFIG_KEY = 'xiaozhi_remote_mqtt'
export const VISION_CONFIG_KEY = 'xiaozhi_vision_cfg'

export const DEFAULT_CONFIG: AppConfig = {
  broker: 'wss://broker.emqx.io:8084/mqtt',
  prefix: '',
  username: '',
  password: '',
  authToken: '',
  rememberSecrets: false,
}

export const DEFAULT_VISION_CONFIG: VisionConfig = {
  apiUrl: 'http://127.0.0.1:8000',
  apiKey: '',
  lanUrl: '',
  sendMode: 'tts_play',
  ttsVoice: 'gtts',
  msgPrefix: 'Qua camera mình thấy: ',
  autoReplyRpc: true,
}

export const BROKERS: BrokerPreset[] = [
  {
    id: 'emqx_cloud',
    name: 'EMQX Cloud Serverless · WSS 8084 (Khuyên dùng)',
    url: '',
    hint: 'Nhập wss://<deployment>.emqxsl.com:8084/mqtt và Username/Password ACL',
  },
  {
    id: 'emqx_public_wss',
    name: 'EMQX Public · WSS 8084 (Fallback, nên đặt Prefix ngẫu nhiên + Token)',
    url: 'wss://broker.emqx.io:8084/mqtt',
  },
  {
    id: 'emqx_public_ws',
    name: 'EMQX Public · WS 8083 (Không mã hóa - chỉ debug)',
    url: 'ws://broker.emqx.io:8083/mqtt',
  },
]

export const EMOTIONS: readonly [string, string, string][] = [
  ['neutral', 'Bình thường', '😐'],
  ['happy', 'Vui vẻ', '😄'],
  ['sad', 'Buồn', '😢'],
  ['angry', 'Tức giận', '😠'],
  ['sleepy', 'Buồn ngủ', '😴'],
  ['loving', 'Yêu thích', '😍'],
  ['surprised', 'Ngạc nhiên', '😲'],
  ['thinking', 'Suy nghĩ', '🤔'],
]

export const BLINK_OPTIONS = [
  { value: 250, label: 'Nhanh (250ms)' },
  { value: 500, label: 'Vừa (500ms)' },
  { value: 1000, label: 'Chậm (1000ms)' },
] as const

export function cleanPrefix(value: string): string {
  return value.trim().replace(/^\/+|\/+$/g, '')
}

export function generateRandomPrefix(): string {
  const bytes = new Uint8Array(6)
  if (typeof crypto !== 'undefined' && crypto.getRandomValues) {
    crypto.getRandomValues(bytes)
  } else {
    for (let i = 0; i < bytes.length; i++) bytes[i] = Math.floor(Math.random() * 256)
  }
  const hex = Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('')
  return `xz/${hex}`
}

export function isPublicBrokerUrl(brokerUrl: string): boolean {
  const lower = brokerUrl.toLowerCase()
  return lower.includes('broker.emqx.io') || lower.includes('broker.hivemq.com') || lower.includes('test.mosquitto.org')
}

export function getSecurityWarnings(config: AppConfig): string[] {
  const warnings: string[] = []
  const broker = config.broker.trim().toLowerCase()
  if (broker.startsWith('ws://')) {
    warnings.push('Đang dùng ws:// không mã hóa TLS.')
  }
  if (broker.includes('hivemq.com') && !broker.includes('broker.hivemq.com')) {
    warnings.push('Lưu ý: HiveMQ Cloud Serverless ngừng hoạt động 31/12/2026.')
  }
  if (isPublicBrokerUrl(broker) && !config.username.trim() && !config.authToken.trim()) {
    warnings.push('Đang dùng Public Broker không có Username/Token. Nên dùng EMQX Cloud Serverless hoặc đặt Prefix ngẫu nhiên + Auth Token.')
  }
  return warnings
}

export function exportShareConfigJson(config: AppConfig): string {
  let host = ''
  let useTls = true
  try {
    const parsed = new URL(config.broker.trim())
    host = parsed.hostname
    useTls = parsed.protocol === 'wss:' || parsed.protocol === 'mqtts:'
  } catch {
    host = config.broker.trim()
  }
  const payload: ShareConfigV1 = {
    version: 1,
    name: 'XiaoZhi',
    broker_host: host,
    mqtt_port: useTls ? 8883 : 1883,
    ws_url: config.broker.trim(),
    prefix: cleanPrefix(config.prefix),
    username: config.username.trim(),
    use_tls: useTls,
  }
  return JSON.stringify(payload, null, 2)
}

export function parseShareConfigJson(raw: string, current: AppConfig): AppConfig {
  const data = JSON.parse(raw) as ShareConfigV1
  if (!data || typeof data !== 'object') {
    throw new Error('JSON cấu hình không hợp lệ')
  }
  let broker = current.broker
  if (typeof data.ws_url === 'string' && /^wss?:\/\//i.test(data.ws_url.trim())) {
    broker = data.ws_url.trim()
  } else if (typeof data.broker_host === 'string' && data.broker_host.trim()) {
    const useTls = data.use_tls !== false
    broker = `${useTls ? 'wss' : 'ws'}://${data.broker_host.trim()}:${useTls ? 8084 : 8083}/mqtt`
  }
  return {
    ...current,
    broker,
    prefix: typeof data.prefix === 'string' ? cleanPrefix(data.prefix) : current.prefix,
    username: typeof data.username === 'string' ? data.username.trim() : current.username,
    ...(typeof data.auth_token === 'string' && data.auth_token ? { authToken: data.auth_token } : {}),
  }
}

export function readStoredConfig(): AppConfig {
  try {
    const saved = localStorage.getItem(CONFIG_KEY)
    if (saved) {
      const parsed = JSON.parse(saved) as Partial<AppConfig>
      return {
        ...DEFAULT_CONFIG,
        ...parsed,
        password: parsed.rememberSecrets ? (parsed.password || '') : '',
        authToken: parsed.rememberSecrets ? (parsed.authToken || '') : '',
      }
    }
  } catch (error) {
    console.error('Unable to read saved MQTT configuration', error)
  }
  return DEFAULT_CONFIG
}

export function persistConfig(config: AppConfig): void {
  const toSave: AppConfig = config.rememberSecrets
    ? config
    : { ...config, password: '', authToken: '' }
  localStorage.setItem(CONFIG_KEY, JSON.stringify(toSave))
}

export function readStoredVisionConfig(): VisionConfig {
  try {
    const saved = localStorage.getItem(VISION_CONFIG_KEY)
    if (saved) return { ...DEFAULT_VISION_CONFIG, ...(JSON.parse(saved) as Partial<VisionConfig>) }
  } catch (error) {
    console.error('Unable to read saved Vision configuration', error)
  }
  return DEFAULT_VISION_CONFIG
}
