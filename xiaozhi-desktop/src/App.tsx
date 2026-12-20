import { useCallback, useEffect, useRef, useState, type ReactNode } from 'react'
import type { MqttClient } from 'mqtt'
import {
  Activity,
  ArrowDown,
  ArrowLeft,
  ArrowRight,
  ArrowUp,
  AudioLines,
  Battery,
  Bot,
  CalendarDays,
  Camera,
  Check,
  Clock3,
  Cloud,
  Copy,
  Download,
  Gamepad2,
  KeyRound,
  Lightbulb,
  ListMusic,
  MessageCircle,
  Mic,
  Music2,
  Power,
  Radio,
  RefreshCw,
  RotateCw,
  Send,
  Settings2,
  ShieldAlert,
  ShieldCheck,
  Smile,
  Square,
  Speaker,
  Terminal,
  Trash2,
  Upload,
  Volume2,
  VolumeX,
  Wifi,
  X,
  Zap,
  type LucideIcon,
} from 'lucide-react'
import { buildCommandPayload, createDesktopMqttClient } from './lib/mqttClient'
import {
  BLINK_OPTIONS,
  BROKERS,
  EMOTIONS,
  VISION_CONFIG_KEY,
  cleanPrefix,
  exportShareConfigJson,
  generateRandomPrefix,
  getSecurityWarnings,
  parseShareConfigJson,
  persistConfig,
  readStoredConfig,
  readStoredVisionConfig,
  type Ack,
  type AppConfig,
  type ChatMessage,
  type SavedWifi,
  type ScannedWifi,
  type Schedule,
  type Telemetry,
  type VisionConfig,
} from './lib/protocol'
import './App.css'

type TabId = 'drive' | 'chat' | 'webcam' | 'audio' | 'schedule' | 'system'
type ConnectionState = 'disconnected' | 'connecting' | 'connected'
type LogEntry = { time: string; message: string; kind: 'info' | 'success' | 'error' | 'command' }

const tabs: { id: TabId; label: string; icon: LucideIcon }[] = [
  { id: 'drive', label: 'Điều khiển xe', icon: Gamepad2 },
  { id: 'chat', label: 'Chat & Cảm xúc', icon: MessageCircle },
  { id: 'webcam', label: 'Webcam & AI', icon: Camera },
  { id: 'audio', label: 'Âm thanh & Nhạc', icon: Music2 },
  { id: 'schedule', label: 'Lịch biểu', icon: CalendarDays },
  { id: 'system', label: 'Hệ thống & Wi-Fi', icon: Terminal },
]

function App() {
  const [config, setConfig] = useState<AppConfig>(() => {
    const saved = readStoredConfig()
    const params = new URLSearchParams(window.location.search)
    const broker = params.get('broker')
    const prefix = params.get('prefix')
    return {
      ...saved,
      ...(broker ? { broker } : {}),
      ...(prefix ? { prefix: cleanPrefix(prefix) } : {}),
    }
  })
  const [draft, setDraft] = useState<AppConfig>(config)
  const [importText, setImportText] = useState('')
  const [showImport, setShowImport] = useState(false)
  const [visionConfig, setVisionConfig] = useState<VisionConfig>(() => readStoredVisionConfig())
  const [activeTab, setActiveTab] = useState<TabId>('drive')
  const [connection, setConnection] = useState<ConnectionState>('disconnected')
  const [deviceOnline, setDeviceOnline] = useState<boolean | null>(null)
  const [modalOpen, setModalOpen] = useState(false)
  const [toast, setToast] = useState<{ text: string; error?: boolean } | null>(null)
  const [telemetry, setTelemetry] = useState<Telemetry>({})
  const [logs, setLogs] = useState<LogEntry[]>([])
  const [duration, setDuration] = useState('1000')
  const [blinkMs, setBlinkMs] = useState(500)
  const [volume, setVolume] = useState(50)
  const [chatText, setChatText] = useState('')
  const [chat, setChat] = useState<ChatMessage[]>([])
  const [musicUrl, setMusicUrl] = useState('')
  const [songs, setSongs] = useState<{ name: string; url: string }[]>([])
  const [selectedSong, setSelectedSong] = useState('')
  const [scheduleTitle, setScheduleTitle] = useState('')
  const [scheduleTime, setScheduleTime] = useState('')
  const [scheduleRepeat, setScheduleRepeat] = useState('once')
  const [schedules, setSchedules] = useState<Schedule[]>([])
  const [wifiNetworks, setWifiNetworks] = useState<SavedWifi[] | null>(null)
  const [scannedWifi, setScannedWifi] = useState<ScannedWifi[]>([])
  const [newWifiSsid, setNewWifiSsid] = useState('')
  const [newWifiPass, setNewWifiPass] = useState('')
  const [quickPrefix, setQuickPrefix] = useState(config.prefix)
  const [webcamActive, setWebcamActive] = useState(false)
  const [detecting, setDetecting] = useState(false)
  const [lastDescription, setLastDescription] = useState('')
  const [apiStatus, setApiStatus] = useState<string>('--')
  const [ttsPreviewUrl, setTtsPreviewUrl] = useState('')

  const clientRef = useRef<MqttClient | null>(null)
  const toastTimer = useRef<ReturnType<typeof setTimeout> | null>(null)
  const initialConfig = useRef(config)
  const activeConfigRef = useRef(config)
  const visionConfigRef = useRef(visionConfig)
  const videoRef = useRef<HTMLVideoElement | null>(null)
  const canvasRef = useRef<HTMLCanvasElement | null>(null)
  const streamRef = useRef<MediaStream | null>(null)

  useEffect(() => {
    activeConfigRef.current = config
  }, [config])

  useEffect(() => {
    visionConfigRef.current = visionConfig
    try {
      localStorage.setItem(VISION_CONFIG_KEY, JSON.stringify(visionConfig))
    } catch {
      // ignore storage errors
    }
  }, [visionConfig])

  const addLog = useCallback((message: string, kind: LogEntry['kind'] = 'info') => {
    setLogs((current) => [
      ...current.slice(-119),
      {
        time: new Date().toLocaleTimeString('vi-VN'),
        message,
        kind,
      },
    ])
  }, [])

  const notify = useCallback((text: string, error = false) => {
    setToast({ text, error })
    if (toastTimer.current) clearTimeout(toastTimer.current)
    toastTimer.current = setTimeout(() => setToast(null), 3200)
  }, [])

  const sendCommand = useCallback((command: Record<string, unknown>, silent = false) => {
    const client = clientRef.current
    const current = activeConfigRef.current
    if (!client || !client.connected) {
      if (!silent) notify('Chưa kết nối MQTT Broker', true)
      return false
    }
    const payload = buildCommandPayload(command, current.authToken)
    client.publish(`${current.prefix}/cmd`, payload, { qos: 0 }, (error) => {
      if (error) {
        addLog(`Publish error: ${error.message}`, 'error')
        notify(`Không gửi được lệnh: ${error.message}`, true)
      }
    })
    addLog(`CMD → ${JSON.stringify(command)}`, 'command')
    return true
  }, [addLog, notify])

  const captureFrameBlob = useCallback(async (): Promise<Blob> => {
    const video = videoRef.current
    const canvas = canvasRef.current
    if (!video || !canvas || !streamRef.current) {
      throw new Error('Webcam chưa được bật')
    }
    const width = video.videoWidth || 640
    const height = video.videoHeight || 480
    canvas.width = width
    canvas.height = height
    const ctx = canvas.getContext('2d')
    if (!ctx) throw new Error('Không khởi tạo được canvas')
    ctx.drawImage(video, 0, 0, width, height)
    return new Promise<Blob>((resolve, reject) => {
      canvas.toBlob((blob) => (blob ? resolve(blob) : reject(new Error('Không tạo được ảnh JPEG'))), 'image/jpeg', 0.85)
    })
  }, [])

  const callVlmDetect = useCallback(async (blob: Blob): Promise<string> => {
    const vcfg = visionConfigRef.current
    const base = vcfg.apiUrl.trim().replace(/\/+$/, '')
    const formData = new FormData()
    formData.append('image', blob, 'webcam.jpg')
    const headers: Record<string, string> = {}
    if (vcfg.apiKey.trim()) headers['X-API-Key'] = vcfg.apiKey.trim()
    const res = await fetch(`${base}/api/detect`, { method: 'POST', headers, body: formData })
    const data = await res.json().catch(() => ({})) as { description?: string; detail?: string }
    if (!res.ok) throw new Error(data.detail || `HTTP ${res.status}`)
    return (data.description || '').trim()
  }, [])

  const handleVisionRpcRequest = useCallback(async (prefix: string, rawPayload: string) => {
    const client = clientRef.current
    if (!client || !client.connected) return
    let req: { id?: string; question?: string }
    try {
      req = JSON.parse(rawPayload) as { id?: string; question?: string }
    } catch {
      return
    }
    const reqId = typeof req.id === 'string' ? req.id : ''
    if (!reqId) return
    if (!visionConfigRef.current.autoReplyRpc) {
      addLog(`VISION RPC [${reqId}] bị bỏ qua vì đã tắt tự trả lời`, 'info')
      return
    }
    addLog(`VISION RPC ← ${req.question || 'Nhận diện ảnh'}`, 'info')
    try {
      const blob = await captureFrameBlob()
      const description = await callVlmDetect(blob)
      setLastDescription(description)
      const response = JSON.stringify({
        id: reqId,
        status: 'ok',
        result: { description, objects: description ? [description] : [] },
      })
      client.publish(`${prefix}/vision/response`, response, { qos: 1 })
      addLog(`VISION RPC → ${description}`, 'success')
    } catch (error) {
      const message = error instanceof Error ? error.message : String(error)
      const response = JSON.stringify({ id: reqId, status: 'error', error: message })
      client.publish(`${prefix}/vision/response`, response, { qos: 1 })
      addLog(`VISION RPC lỗi: ${message}`, 'error')
    }
  }, [addLog, callVlmDetect, captureFrameBlob])

  const handleAck = useCallback((ack: Ack) => {
    if (ack.status !== 'ok') {
      notify(ack.message || 'Lệnh thất bại', true)
      return
    }
    if (['ping', 'get_state', 'get_info', 'state'].includes(ack.cmd || '') && ack.data) {
      const data = ack.data as Telemetry
      setTelemetry(data)
      if (typeof data.volume === 'number') setVolume(data.volume)
      if (typeof data.light_blink_ms === 'number') setBlinkMs(data.light_blink_ms)
    } else if (ack.cmd === 'chat_history' && Array.isArray(ack.data)) {
      setChat(ack.data as ChatMessage[])
    } else if (ack.cmd === 'schedule_list' && Array.isArray(ack.data)) {
      setSchedules(ack.data as Schedule[])
    } else if (ack.cmd === 'wifi_list' && Array.isArray(ack.data)) {
      setWifiNetworks((ack.data as { index?: number; ssid?: string }[]).map((net, i) => ({
        index: typeof net.index === 'number' ? net.index : i,
        ssid: net.ssid || '',
      })))
    } else if (ack.cmd === 'wifi_scan' && Array.isArray(ack.data)) {
      setScannedWifi(ack.data as ScannedWifi[])
      notify(`Đã quét thấy ${ack.data.length} mạng Wi-Fi`)
    } else if (ack.cmd === 'wifi_add' || ack.cmd === 'wifi_delete') {
      notify(ack.message || 'Đã cập nhật Wi-Fi')
      sendCommand({ cmd: 'wifi_list' }, true)
    } else if (ack.cmd === 'wifi_select' || ack.cmd === 'wifi_config_mode') {
      notify(ack.message || 'Thiết bị đang chuyển chế độ Wi-Fi')
    } else if (ack.cmd === 'schedule_add' || ack.cmd === 'schedule_delete') {
      notify(ack.message || 'Đã cập nhật lịch')
      sendCommand({ cmd: 'schedule_list' }, true)
    }
  }, [notify, sendCommand])

  const disconnect = useCallback(() => {
    const client = clientRef.current
    clientRef.current = null
    if (client) client.end(true)
    setConnection('disconnected')
    setDeviceOnline(null)
  }, [])

  const connect = useCallback((nextConfig = config) => {
    const prefix = cleanPrefix(nextConfig.prefix)
    if (!prefix) {
      notify('Vui lòng nhập Topic Prefix (vd: xz/9f3c7a12b4e8)', true)
      return
    }
    if (!/^wss?:\/\//i.test(nextConfig.broker.trim())) {
      notify('Broker URL phải bắt đầu bằng ws:// hoặc wss://', true)
      return
    }
    disconnect()
    const normalized = { ...nextConfig, prefix, broker: nextConfig.broker.trim() }
    setConfig(normalized)
    activeConfigRef.current = normalized
    setQuickPrefix(prefix)
    setConnection('connecting')
    addLog(`Đang kết nối ${normalized.broker} · ${prefix}`, 'info')
    const client = createDesktopMqttClient(normalized)
    clientRef.current = client
    client.on('connect', () => {
      if (clientRef.current !== client) return
      setConnection('connected')
      setDeviceOnline(null)
      addLog('Đã kết nối MQTT Broker', 'success')
      client.subscribe(`${prefix}/status`, { qos: 1 })
      client.subscribe(`${prefix}/state`, { qos: 0 })
      client.subscribe(`${prefix}/ack`, { qos: 0 })
      client.subscribe(`${prefix}/vision/request`, { qos: 1 }, (error) => {
        if (error) {
          addLog(`Subscribe error: ${error.message}`, 'error')
          notify(`Không đăng ký được topic: ${error.message}`, true)
          return
        }
        client.publish(`${prefix}/cmd`, buildCommandPayload({ cmd: 'ping' }, normalized.authToken))
      })
    })
    client.on('reconnect', () => {
      if (clientRef.current === client) {
        setConnection('connecting')
        addLog('Đang kết nối lại...', 'info')
      }
    })
    client.on('offline', () => {
      if (clientRef.current === client) {
        setConnection('disconnected')
        addLog('MQTT Broker offline', 'error')
      }
    })
    client.on('error', (error) => {
      if (clientRef.current === client) {
        addLog(`MQTT error: ${error.message}`, 'error')
        notify(`Lỗi MQTT: ${error.message}`, true)
      }
    })
    client.on('message', (topic, payload) => {
      if (clientRef.current !== client) return
      const message = payload.toString()
      if (topic === `${prefix}/status`) {
        const online = message.trim() === 'online'
        setDeviceOnline(online)
        addLog(`STATUS: ${message}`, online ? 'success' : 'error')
        return
      }
      if (topic === `${prefix}/vision/request`) {
        void handleVisionRpcRequest(prefix, message)
        return
      }
      try {
        const data = JSON.parse(message) as Telemetry & Ack
        if (topic === `${prefix}/state`) {
          setTelemetry(data)
          setDeviceOnline(true)
          if (typeof data.volume === 'number') setVolume(data.volume)
          if (typeof data.light_blink_ms === 'number') setBlinkMs(data.light_blink_ms)
        } else if (topic === `${prefix}/ack`) {
          addLog(`ACK [${data.cmd || ''}]: ${message}`, data.status === 'ok' ? 'success' : 'error')
          handleAck(data)
        }
      } catch {
        addLog(`RAW (${topic}): ${message}`)
      }
    })
  }, [addLog, config, disconnect, handleAck, handleVisionRpcRequest, notify])

  const connectOnStartup = useRef(connect)

  useEffect(() => {
    if (initialConfig.current.prefix) connectOnStartup.current(initialConfig.current)
  }, [])

  useEffect(() => {
    fetch('https://api.github.com/repos/tomhumvlog-dotcom/xiaozhi-music/git/trees/main?recursive=1')
      .then((response) => {
        if (!response.ok) throw new Error(`GitHub returned ${response.status}`)
        return response.json() as Promise<{ tree?: { path: string }[] }>
      })
      .then((data) => {
        const available = (data.tree || [])
          .filter((file) => /\.(ogg|opus)$/i.test(file.path))
          .map((file) => ({
            name: file.path,
            url: `https://raw.githubusercontent.com/tomhumvlog-dotcom/xiaozhi-music/main/${file.path}`,
          }))
        setSongs(available)
      })
      .catch((error: unknown) => {
        addLog(`Không tải được kho nhạc: ${error instanceof Error ? error.message : String(error)}`, 'error')
      })
    return () => {
      const client = clientRef.current
      clientRef.current = null
      if (client) client.end(true)
      if (streamRef.current) {
        streamRef.current.getTracks().forEach((track) => track.stop())
        streamRef.current = null
      }
      if (toastTimer.current) clearTimeout(toastTimer.current)
    }
  }, [addLog])

  const startWebcam = async () => {
    try {
      const stream = await navigator.mediaDevices.getUserMedia({ video: { width: { ideal: 1280 }, height: { ideal: 720 } }, audio: false })
      streamRef.current = stream
      if (videoRef.current) videoRef.current.srcObject = stream
      setWebcamActive(true)
      addLog('Đã bật Webcam (sẵn sàng trả lời MCP vision/request)', 'success')
    } catch (error) {
      notify(`Không mở được webcam: ${error instanceof Error ? error.message : String(error)}`, true)
    }
  }

  const stopWebcam = () => {
    if (streamRef.current) {
      streamRef.current.getTracks().forEach((track) => track.stop())
      streamRef.current = null
    }
    if (videoRef.current) videoRef.current.srcObject = null
    setWebcamActive(false)
  }

  const checkVisionApi = async () => {
    const base = visionConfig.apiUrl.trim().replace(/\/+$/, '')
    setApiStatus('Đang kiểm tra...')
    try {
      const res = await fetch(`${base}/health/model`)
      const data = await res.json().catch(() => ({})) as { model?: string; detail?: string }
      if (!res.ok) throw new Error(data.detail || `HTTP ${res.status}`)
      setApiStatus(`OK (${data.model || 'ready'})`)
      notify('Vision API sẵn sàng')
    } catch (error) {
      setApiStatus('Lỗi kết nối')
      notify(`Lỗi Vision API: ${error instanceof Error ? error.message : String(error)}`, true)
    }
  }

  const detectLanIp = async () => {
    const base = visionConfig.apiUrl.trim().replace(/\/+$/, '')
    try {
      const res = await fetch(`${base}/api/lan-ip`)
      const data = await res.json() as { ip?: string }
      if (!res.ok || !data.ip) throw new Error('Không lấy được IP LAN')
      let port = '8000'
      try {
        const parsed = new URL(base)
        port = parsed.port || (parsed.protocol === 'https:' ? '443' : '80')
      } catch {
        // default 8000
      }
      const nextUrl = `http://${data.ip}:${port}`
      setVisionConfig((cur) => ({ ...cur, lanUrl: nextUrl }))
      notify(`Đã cập nhật LAN URL: ${nextUrl}`)
    } catch (error) {
      notify(`Lỗi dò IP LAN: ${error instanceof Error ? error.message : String(error)}`, true)
    }
  }

  const captureAndDescribe = async () => {
    if (detecting) return
    setDetecting(true)
    try {
      const blob = await captureFrameBlob()
      const description = await callVlmDetect(blob)
      setLastDescription(description)
      addLog(`VISION → ${description}`, 'success')
      if (visionConfig.sendMode === 'chat_text' && description) {
        sendCommand({ cmd: 'chat_text', text: `${visionConfig.msgPrefix}${description}` }, true)
      } else if (visionConfig.sendMode === 'tts_play' && description && visionConfig.lanUrl.trim()) {
        const base = visionConfig.apiUrl.trim().replace(/\/+$/, '')
        const headers: Record<string, string> = { 'Content-Type': 'application/json' }
        if (visionConfig.apiKey.trim()) headers['X-API-Key'] = visionConfig.apiKey.trim()
        const ttsRes = await fetch(`${base}/api/tts`, {
          method: 'POST',
          headers,
          body: JSON.stringify({ text: `${visionConfig.msgPrefix}${description}`, voice: visionConfig.ttsVoice }),
        })
        const ttsData = await ttsRes.json().catch(() => ({})) as { path?: string; detail?: string }
        if (!ttsRes.ok || !ttsData.path) throw new Error(ttsData.detail || `TTS HTTP ${ttsRes.status}`)
        setTtsPreviewUrl(`${base}${ttsData.path}`)
        sendCommand({ cmd: 'play', url: `${visionConfig.lanUrl.trim().replace(/\/+$/, '')}${ttsData.path}` }, true)
      }
      notify('Đã nhận diện ảnh')
    } catch (error) {
      notify(`Lỗi nhận diện: ${error instanceof Error ? error.message : String(error)}`, true)
    } finally {
      setDetecting(false)
    }
  }

  const saveAndConnect = () => {
    const next = { ...draft, prefix: cleanPrefix(draft.prefix), broker: draft.broker.trim() }
    if (!next.broker || !next.prefix) {
      notify('Cần nhập Broker URL và Topic Prefix', true)
      return
    }
    try {
      persistConfig(next)
    } catch (error) {
      notify(`Không lưu được cấu hình: ${error instanceof Error ? error.message : String(error)}`, true)
      return
    }
    setConfig(next)
    setQuickPrefix(next.prefix)
    setModalOpen(false)
    connect(next)
  }

  const quickConnect = () => {
    const next = { ...config, prefix: cleanPrefix(quickPrefix) }
    setDraft(next)
    try {
      persistConfig(next)
    } catch (error) {
      notify(`Không lưu được cấu hình: ${error instanceof Error ? error.message : String(error)}`, true)
      return
    }
    connect(next)
  }

  const handleExportJson = () => {
    const json = exportShareConfigJson(draft)
    navigator.clipboard?.writeText(json)
      .then(() => notify('Đã copy Config JSON (không gồm mật khẩu/token)'))
      .catch(() => {
        setImportText(json)
        setShowImport(true)
      })
  }

  const handleImportJson = () => {
    try {
      const merged = parseShareConfigJson(importText, draft)
      setDraft(merged)
      setShowImport(false)
      setImportText('')
      notify('Đã nhập cấu hình JSON — hãy kiểm tra mật khẩu/token rồi nhấn Lưu & Kết nối')
    } catch (error) {
      notify(error instanceof Error ? error.message : 'JSON không hợp lệ', true)
    }
  }

  const changeTab = (tab: TabId) => {
    setActiveTab(tab)
    if (tab === 'chat' && connection === 'connected') sendCommand({ cmd: 'chat_history' }, true)
    if (tab === 'schedule' && connection === 'connected') sendCommand({ cmd: 'schedule_list' }, true)
    if (tab === 'system' && connection === 'connected') sendCommand({ cmd: 'wifi_list' }, true)
  }

  const sendChat = () => {
    const text = chatText.trim()
    if (!text) return
    if (sendCommand({ cmd: 'chat_text', text })) {
      setChatText('')
      notify('Đã gửi tin nhắn')
      window.setTimeout(() => sendCommand({ cmd: 'chat_history' }, true), 1500)
    }
  }

  const sendVolume = (value: number) => sendCommand({ cmd: 'volume', volume: value })

  const addSchedule = () => {
    if (!scheduleTitle.trim() || !scheduleTime) {
      notify('Nhập nội dung và thời gian', true)
      return
    }
    if (sendCommand({
      cmd: 'schedule_add',
      title: scheduleTitle.trim(),
      time: scheduleTime.replace('T', ' ').slice(0, 16),
      repeat: scheduleRepeat,
    })) setScheduleTitle('')
  }

  const warnings = getSecurityWarnings(config)
  const draftWarnings = getSecurityWarnings(draft)
  const uptime = Math.floor((telemetry.uptime || 0) / 3600)
  const uptimeMinutes = Math.floor(((telemetry.uptime || 0) % 3600) / 60)
  const ram = telemetry.free_ram ? `${Math.round(telemetry.free_ram / 1024)} KB` : ''
  const isSecureBroker = config.broker.trim().toLowerCase().startsWith('wss://')
  const hasAuth = Boolean(config.username.trim() || config.authToken.trim())

  return (
    <div className="app-shell">
      <header className="topbar">
        <div className="topbar-inner">
          <div className="brand">
            <div className="brand-mark"><Bot size={23} /></div>
            <div>
              <div className="brand-name">XIAOZHI <span>DESKTOP</span></div>
              <div className="brand-prefix">{config.prefix || 'Chưa kết nối'}</div>
            </div>
          </div>
          <div className="header-actions">
            <span className={`status-pill ${isSecureBroker && hasAuth ? 'broker-connected' : 'broker-connecting'}`} title={warnings.join(' | ') || 'TLS + Auth'}>
              {isSecureBroker && hasAuth ? <ShieldCheck size={13} /> : <ShieldAlert size={13} />}
              {isSecureBroker ? (hasAuth ? 'TLS+Auth' : 'TLS (Chưa Auth)') : 'Không TLS'}
            </span>
            <span className={`status-pill broker-${connection}`}>
              <i /> {connection === 'connected' ? 'Broker: OK' : connection === 'connecting' ? 'Đang nối...' : 'Broker: Ngắt'}
            </span>
            <span className={`status-pill device-${deviceOnline === true ? 'online' : deviceOnline === false ? 'offline' : 'unknown'}`}>
              <i /> Robot: {deviceOnline === true ? 'Online' : deviceOnline === false ? 'Offline' : '--'}
            </span>
            <button className="icon-button" aria-label="Cài đặt MQTT" onClick={() => { setDraft(config); setShowImport(false); setModalOpen(true) }}>
              <Settings2 size={17} />
            </button>
          </div>
        </div>
      </header>

      <main className="main-content">
        {connection !== 'connected' && (
          <section className="connect-banner">
            <div className="connect-copy">
              <strong>Kết nối điều khiển qua MQTT Broker</strong>
              <span>Nhập <code>Topic Prefix</code> (VD: <code>xz/9f3c7a12b4e8</code>) hoặc mở Cài đặt để nhập Config JSON</span>
            </div>
            <div className="connect-form">
              <input aria-label="Topic Prefix" value={quickPrefix} onChange={(event) => setQuickPrefix(event.target.value)} onKeyDown={(event) => { if (event.key === 'Enter') quickConnect() }} placeholder="xz/xxxxxxxxxxxx" />
              <button className="button button-primary" onClick={quickConnect}><Cloud size={15} /> Kết nối</button>
            </div>
          </section>
        )}

        {warnings.length > 0 && (
          <section className="connect-banner" style={{ borderColor: 'rgba(245, 158, 11, 0.45)', background: 'rgba(120, 53, 15, 0.18)' }}>
            <div className="connect-copy">
              <strong><ShieldAlert size={14} style={{ display: 'inline', verticalAlign: '-2px', marginRight: 6 }} />Lưu ý bảo mật</strong>
              <span>{warnings.join(' ')}</span>
            </div>
            <button className="button button-muted compact" onClick={() => { setDraft(config); setModalOpen(true) }}>Cấu hình ngay</button>
          </section>
        )}

        <section className="telemetry-grid" aria-label="Trạng thái thiết bị">
          <TelemetryCard label="Trạng thái" value={telemetry.state_vi || telemetry.state || '--'} icon={Activity} />
          <TelemetryCard label="Pin / Nguồn" value={typeof telemetry.battery === 'number' ? (telemetry.battery >= 0 ? `${telemetry.battery}%` : 'Cắm nguồn') : '--'} icon={Battery} />
          <TelemetryCard label="IP Nội bộ" value={telemetry.ip ? `${telemetry.ip}${telemetry.wifi_ssid ? ` (${telemetry.wifi_ssid})` : ''}` : '--'} icon={Wifi} mono />
          <TelemetryCard label="Đèn (Nhấp nháy)" value={telemetry.light_on ? `Bật · ${telemetry.light_blink_ms || blinkMs}ms` : 'Tắt'} icon={Lightbulb} />
          <TelemetryCard label="Uptime / RAM" value={`${uptime}h ${uptimeMinutes}m${ram ? ` · ${ram}` : ''}`} icon={Clock3} />
        </section>

        <nav className="tab-bar" aria-label="Các chức năng">
          {tabs.map(({ id, label, icon: Icon }) => (
            <button key={id} className={`tab-button ${activeTab === id ? 'active' : ''}`} onClick={() => changeTab(id)}>
              <Icon size={16} /> {label}
            </button>
          ))}
        </nav>

        {activeTab === 'drive' && (
          <section className="content-grid drive-grid">
            <Panel title="Điều khiển di chuyển" icon={Gamepad2} trailing={
              <label className="duration-control">Thời lượng
                <select value={duration} onChange={(event) => setDuration(event.target.value)}>
                  <option value="300">0.3s</option><option value="500">0.5s</option><option value="1000">1s</option><option value="2000">2s</option><option value="5000">5s</option>
                </select>
              </label>
            }>
              <div className="dpad">
                <DriveButton className="purple" icon={RotateCw} label="Lắc lư" action="wiggle" sendCommand={sendCommand} duration={duration} />
                <DriveButton className="green" icon={ArrowUp} label="Tiến" action="forward" sendCommand={sendCommand} duration={duration} />
                <DriveButton className="indigo" icon={RotateCw} label="Quay 360°" action="turn_around" sendCommand={sendCommand} duration={duration} />
                <DriveButton className="blue" icon={ArrowLeft} label="Trái" action="left" sendCommand={sendCommand} duration={duration} />
                <DriveButton className="red" icon={Square} label="Dừng" action="stop" sendCommand={sendCommand} duration={duration} />
                <DriveButton className="blue" icon={ArrowRight} label="Phải" action="right" sendCommand={sendCommand} duration={duration} />
                <span />
                <DriveButton className="amber" icon={ArrowDown} label="Lùi" action="backward" sendCommand={sendCommand} duration={duration} />
                <span />
              </div>
            </Panel>
            <Panel title="Đèn nhấp nháy, còi & thao tác nhanh" icon={Zap}>
              <label className="duration-control" style={{ marginBottom: 10, justifyContent: 'space-between', width: '100%' }}>
                Chu kỳ nhấp nháy đèn
                <select value={blinkMs} onChange={(event) => setBlinkMs(Number(event.target.value))}>
                  {BLINK_OPTIONS.map((opt) => <option key={opt.value} value={opt.value}>{opt.label}</option>)}
                </select>
              </label>
              <div className="quick-actions">
                <ActionButton icon={Lightbulb} label="Bật nhấp nháy" tone="yellow" onClick={() => sendCommand({ cmd: 'light', on: true, blink_ms: blinkMs })} />
                <ActionButton icon={Lightbulb} label="Tắt đèn" onClick={() => sendCommand({ cmd: 'light', on: false })} />
                <ActionButton icon={AudioLines} label="Bấm còi" tone="orange" onClick={() => sendCommand({ cmd: 'horn' })} />
                <ActionButton icon={Mic} label="Đánh thức Mic" tone="cyan" onClick={() => sendCommand({ cmd: 'chat_toggle' })} />
                <ActionButton icon={VolumeX} label="Dừng tiếng" tone="red" onClick={() => sendCommand({ cmd: 'stop_audio' })} />
                <ActionButton icon={RefreshCw} label="Cập nhật" tone="green" onClick={() => sendCommand({ cmd: 'ping' })} />
              </div>
              <VolumeControl volume={volume} onChange={setVolume} onCommit={sendVolume} />
            </Panel>
          </section>
        )}

        {activeTab === 'chat' && (
          <section className="content-grid chat-grid">
            <Panel className="chat-panel" title="Trò chuyện từ xa" icon={MessageCircle} trailing={<button className="button button-muted compact" onClick={() => sendCommand({ cmd: 'chat_history' })}><RefreshCw size={14} /> Tải lịch sử</button>}>
              <div className="chat-box">
                {chat.length ? chat.map((message, index) => <div key={`${index}-${message.role}`} className={`chat-message ${message.role}`}>{message.content}</div>) : <div className="empty-state">Tải lịch sử hoặc gửi tin nhắn bên dưới</div>}
              </div>
              <form className="chat-compose" onSubmit={(event) => { event.preventDefault(); sendChat() }}>
                <input value={chatText} onChange={(event) => setChatText(event.target.value)} placeholder="Nhập câu muốn XiaoZhi trả lời..." />
                <button className="button button-primary send-button" aria-label="Gửi tin nhắn"><Send size={16} /></button>
              </form>
            </Panel>
            <Panel title="Màn hình & cảm xúc" icon={Smile} trailing={<span className="muted-text" style={{ fontSize: 12 }}>Hiện tại: {telemetry.display_mode === 'animated' ? 'Sinh động' : 'Mặc định'}</span>}>
              <div className="subsection-title">Chế độ hiển thị OLED</div>
              <div className="two-actions">
                <ActionButton label="Sinh động" tone={telemetry.display_mode === 'animated' ? 'blue' : ''} onClick={() => sendCommand({ cmd: 'display_mode', mode: 'animated', interval_ms: 4000 })} />
                <ActionButton label="Mặc định" tone={telemetry.display_mode !== 'animated' ? 'blue' : ''} onClick={() => sendCommand({ cmd: 'display_mode', mode: 'default' })} />
              </div>
              <div className="subsection-title section-gap">Đổi cảm xúc</div>
              <div className="emotion-grid">
                {EMOTIONS.map(([emotion, label, emoji]) => <button key={emotion} onClick={() => sendCommand({ cmd: 'emotion', emotion })}><span>{emoji}</span>{label}</button>)}
              </div>
            </Panel>
          </section>
        )}

        {activeTab === 'webcam' && (
          <section className="content-grid chat-grid">
            <Panel title="Webcam & Nhận diện (xiaozhi-vlm)" icon={Camera} trailing={<span className="muted-text" style={{ fontSize: 12 }}>API: {apiStatus}</span>}>
              <div style={{ background: '#030712', borderRadius: 12, overflow: 'hidden', aspectRatio: '16/9', display: 'flex', alignItems: 'center', justifyContent: 'center', marginBottom: 12 }}>
                <video ref={videoRef} autoPlay playsInline muted style={{ width: '100%', height: '100%', objectFit: 'cover', display: webcamActive ? 'block' : 'none' }} />
                <canvas ref={canvasRef} style={{ display: 'none' }} />
                {!webcamActive && <span className="muted-text">Nhấn “Bật Camera” để dùng trực tiếp hoặc trả lời MCP self.camera.identify_webcam</span>}
              </div>
              <div className="quick-actions" style={{ gridTemplateColumns: 'repeat(3, minmax(0, 1fr))' }}>
                {!webcamActive
                  ? <ActionButton icon={Camera} label="Bật Camera" tone="green" onClick={() => { void startWebcam() }} />
                  : <ActionButton icon={Square} label="Tắt Camera" tone="red" onClick={stopWebcam} />}
                <ActionButton icon={Zap} label={detecting ? 'Đang nhận diện...' : 'Chụp & Mô tả'} tone="cyan" onClick={() => { void captureAndDescribe() }} />
                <ActionButton icon={RefreshCw} label="Kiểm tra API" onClick={() => { void checkVisionApi() }} />
              </div>
              {lastDescription && (
                <div className="empty-box" style={{ marginTop: 12, textAlign: 'left', color: '#f3f4f6' }}>
                  <strong>Kết quả:</strong> {lastDescription}
                </div>
              )}
              {ttsPreviewUrl && <audio src={ttsPreviewUrl} controls style={{ width: '100%', marginTop: 10, height: 34 }} />}
            </Panel>
            <Panel title="Cấu hình Vision API" icon={Settings2}>
              <label className="field-label">URL API xiaozhi-vlm
                <input value={visionConfig.apiUrl} onChange={(e) => setVisionConfig({ ...visionConfig, apiUrl: e.target.value })} placeholder="http://127.0.0.1:8000" />
              </label>
              <label className="field-label">X-API-Key (tùy chọn)
                <input type="password" value={visionConfig.apiKey} onChange={(e) => setVisionConfig({ ...visionConfig, apiKey: e.target.value })} placeholder="Khớp VLM_API_KEY" />
              </label>
              <label className="field-label">LAN URL để ESP32 tải .ogg
                <div className="inline-form">
                  <input value={visionConfig.lanUrl} onChange={(e) => setVisionConfig({ ...visionConfig, lanUrl: e.target.value })} placeholder="Bấm dò IP LAN" />
                  <button className="button button-muted compact" onClick={() => { void detectLanIp() }}>Dò IP</button>
                </div>
              </label>
              <label className="field-label">Chế độ gửi kết quả
                <select value={visionConfig.sendMode} onChange={(e) => setVisionConfig({ ...visionConfig, sendMode: e.target.value as VisionConfig['sendMode'] })}>
                  <option value="tts_play">Phát giọng đọc TTS (cmd: play .ogg)</option>
                  <option value="chat_text">Gửi văn bản (cmd: chat_text)</option>
                </select>
              </label>
              <label style={{ display: 'flex', alignItems: 'center', gap: 8, fontSize: 13, marginTop: 8, cursor: 'pointer' }}>
                <input type="checkbox" checked={visionConfig.autoReplyRpc} onChange={(e) => setVisionConfig({ ...visionConfig, autoReplyRpc: e.target.checked })} />
                Tự trả lời MCP <code>vision/request</code> khi Webcam đang bật
              </label>
            </Panel>
          </section>
        )}

        {activeTab === 'audio' && (
          <Panel className="audio-panel" title="Âm thanh & nhạc" icon={Speaker}>
            <VolumeControl volume={volume} onChange={setVolume} onCommit={sendVolume} />
            <div className="form-section">
              <h3>Phát nhạc từ URL <span>(OGG / Opus)</span></h3>
              <div className="inline-form">
                <input value={musicUrl} onChange={(event) => setMusicUrl(event.target.value)} placeholder="https://.../song.ogg" />
                <button className="button button-primary" onClick={() => musicUrl.trim() ? sendCommand({ cmd: 'play', url: musicUrl.trim() }) && notify('Đang phát nhạc...') : notify('Nhập URL bài hát', true)}><AudioLines size={15} /> Phát</button>
                <button className="button button-muted" onClick={() => sendCommand({ cmd: 'stop_audio' })}><VolumeX size={15} /> Dừng</button>
              </div>
            </div>
            <div className="form-section">
              <h3>Kho nhạc GitHub <span>tomhumvlog-dotcom/xiaozhi-music</span></h3>
              <div className="inline-form">
                <select value={selectedSong} onChange={(event) => setSelectedSong(event.target.value)}>
                  <option value="">{songs.length ? '-- Chọn bài hát --' : 'Đang tải hoặc không tải được danh sách'}</option>
                  {songs.map((song) => <option key={song.url} value={song.url}>{song.name}</option>)}
                </select>
                <button className="button button-primary" aria-label="Phát bài đã chọn" onClick={() => selectedSong ? sendCommand({ cmd: 'play', url: selectedSong }) && notify('Đang phát nhạc từ GitHub...') : notify('Chọn bài hát', true)}><ListMusic size={16} /> Phát</button>
              </div>
            </div>
          </Panel>
        )}

        {activeTab === 'schedule' && (
          <Panel title="Lịch nhắc nhở" icon={CalendarDays} trailing={<button className="button button-muted compact" onClick={() => sendCommand({ cmd: 'schedule_list' })}><RefreshCw size={14} /> Tải danh sách</button>}>
            <div className="schedule-form">
              <input value={scheduleTitle} onChange={(event) => setScheduleTitle(event.target.value)} placeholder="Nội dung nhắc nhở..." />
              <input type="datetime-local" value={scheduleTime} onChange={(event) => setScheduleTime(event.target.value)} />
              <select value={scheduleRepeat} onChange={(event) => setScheduleRepeat(event.target.value)}>
                <option value="once">Một lần</option><option value="daily">Hàng ngày</option><option value="weekly">Hàng tuần</option>
              </select>
              <button className="button button-primary" onClick={addSchedule}>Thêm</button>
            </div>
            <div className="schedule-list">
              {schedules.length ? schedules.map((item) => {
                const time = item.time || (item.scheduled_at ? new Date(item.scheduled_at * 1000).toLocaleString('vi-VN') : '')
                return <div className="schedule-item" key={item.id}>
                  <div><strong>{item.title || 'Nhắc nhở'}</strong><span>{time} · {item.repeat || 'once'}</span></div>
                  <button className="icon-button danger-icon" aria-label="Xóa lịch" onClick={() => sendCommand({ cmd: 'schedule_delete', schedule_id: Number(item.id) })}><Trash2 size={16} /></button>
                </div>
              }) : <div className="empty-box">Nhấn “Tải danh sách” để xem lịch biểu trên mạch</div>}
            </div>
          </Panel>
        )}

        {activeTab === 'system' && (
          <div className="system-content">
            <Panel title="Quản lý Wi-Fi thiết bị" icon={Wifi} trailing={<div className="system-actions">
              <button className="button button-muted compact" onClick={() => sendCommand({ cmd: 'wifi_scan' })}><Radio size={14} /> Quét</button>
              <button className="button button-muted compact" onClick={() => sendCommand({ cmd: 'wifi_list' })}><Wifi size={14} /> Tải danh sách</button>
              <button className="button button-muted compact" onClick={() => { if (window.confirm('Mở hotspot Xiaozhi-XXXX (Offline control tại http://192.168.4.1:8080)?')) sendCommand({ cmd: 'wifi_config_mode' }) }}><Radio size={14} /> Mở AP / Offline</button>
              <button className="button button-danger compact" onClick={() => { if (window.confirm('Khởi động lại XiaoZhi?')) sendCommand({ cmd: 'reboot' }) }}><Power size={14} /> Reboot</button>
            </div>}>
              <div className="inline-form" style={{ marginBottom: 12 }}>
                <input value={newWifiSsid} onChange={(e) => setNewWifiSsid(e.target.value)} placeholder="SSID Wi-Fi mới" />
                <input type="password" value={newWifiPass} onChange={(e) => setNewWifiPass(e.target.value)} placeholder="Mật khẩu" />
                <button className="button button-primary" onClick={() => {
                  if (!newWifiSsid.trim()) return notify('Nhập SSID', true)
                  if (sendCommand({ cmd: 'wifi_add', ssid: newWifiSsid.trim(), password: newWifiPass })) {
                    setNewWifiSsid('')
                    setNewWifiPass('')
                  }
                }}>Lưu Wi-Fi</button>
              </div>
              {scannedWifi.length > 0 && (
                <div className="wifi-list" style={{ marginBottom: 12 }}>
                  {scannedWifi.map((net, i) => (
                    <button key={`${net.ssid}-${i}`} className="button button-muted compact" onClick={() => setNewWifiSsid(net.ssid)}>
                      {net.ssid} ({net.rssi} dBm)
                    </button>
                  ))}
                </div>
              )}
              <div className="schedule-list">
                {wifiNetworks && wifiNetworks.length ? wifiNetworks.map((net) => (
                  <div className="schedule-item" key={`${net.index}-${net.ssid}`}>
                    <div><strong>{net.ssid}</strong><span>{net.index === 0 ? 'Mạng ưu tiên #1' : `Vị trí #${net.index + 1}`}</span></div>
                    <div className="system-actions">
                      <button className="button button-muted compact" onClick={() => { if (window.confirm(`Chuyển sang "${net.ssid}" và khởi động lại thiết bị?`)) sendCommand({ cmd: 'wifi_select', index: net.index }) }}>Kết nối</button>
                      <button className="icon-button danger-icon" aria-label="Xóa Wi-Fi" onClick={() => { if (window.confirm(`Xóa "${net.ssid}"?`)) sendCommand({ cmd: 'wifi_delete', index: net.index }) }}><Trash2 size={15} /></button>
                    </div>
                  </div>
                )) : <div className="empty-box">Nhấn “Tải danh sách” để xem Wi-Fi đã lưu trên mạch</div>}
              </div>
            </Panel>
            <Panel title="Nhật ký MQTT" icon={Terminal} trailing={<button className="text-button" onClick={() => setLogs([])}>Xóa log</button>}>
              <div className="log-box">{logs.map((entry, index) => <div key={`${entry.time}-${index}`} className={`log-${entry.kind}`}><time>{entry.time}</time>{entry.message}</div>)}</div>
            </Panel>
          </div>
        )}
      </main>

      {modalOpen && <div className="modal-backdrop" onMouseDown={(event) => { if (event.target === event.currentTarget) setModalOpen(false) }}>
        <section className="settings-modal" role="dialog" aria-modal="true" aria-labelledby="settings-title">
          <div className="modal-heading"><h2 id="settings-title"><Settings2 size={19} /> Cấu hình kết nối MQTT</h2><button className="icon-button" aria-label="Đóng" onClick={() => setModalOpen(false)}><X size={18} /></button></div>
          {draftWarnings.length > 0 && (
            <div style={{ fontSize: 12, padding: '8px 10px', borderRadius: 10, background: 'rgba(120, 53, 15, 0.25)', border: '1px solid rgba(245, 158, 11, 0.45)', color: '#fcd34d', marginBottom: 8 }}>
              {draftWarnings.join(' ')}
            </div>
          )}
          <label className="field-label">Preset Broker (Hỗ trợ cả EMQX Cloud & Public)
            <select value={BROKERS.some((broker) => broker.url && broker.url === draft.broker) ? draft.broker : ''} onChange={(event) => { if (event.target.value) setDraft({ ...draft, broker: event.target.value }) }}>
              {BROKERS.map((broker) => <option key={broker.id} value={broker.url}>{broker.name}</option>)}
              <option value="">Tùy chỉnh...</option>
            </select>
          </label>
          <label className="field-label">WebSocket Broker URL<input value={draft.broker} onChange={(event) => setDraft({ ...draft, broker: event.target.value })} placeholder="wss://xxxxxxxx.emqxsl.com:8084/mqtt" /></label>
          <label className="field-label">Topic Prefix của Robot
            <div className="inline-form">
              <input value={draft.prefix} onChange={(event) => setDraft({ ...draft, prefix: event.target.value })} placeholder="xz/xxxxxxxxxxxx" />
              <button className="button button-muted compact" onClick={() => setDraft({ ...draft, prefix: generateRandomPrefix() })}>Ngẫu nhiên</button>
            </div>
          </label>
          <div className="credentials-grid">
            <label className="field-label">Username<input value={draft.username} onChange={(event) => setDraft({ ...draft, username: event.target.value })} placeholder="Tùy chọn" /></label>
            <label className="field-label">Password<input type="password" value={draft.password} onChange={(event) => setDraft({ ...draft, password: event.target.value })} placeholder="Tùy chọn" /></label>
          </div>
          <label className="field-label"><span style={{ display: 'inline-flex', alignItems: 'center', gap: 5 }}><KeyRound size={13} /> Auth Token / PIN lệnh (khuyên dùng với Public Broker)</span>
            <input type="password" value={draft.authToken} onChange={(event) => setDraft({ ...draft, authToken: event.target.value })} placeholder="Để trống nếu ESP32 không bật" />
          </label>
          <label style={{ display: 'flex', alignItems: 'center', gap: 8, fontSize: 12, color: '#cbd5e1', cursor: 'pointer', marginBottom: 8 }}>
            <input type="checkbox" checked={draft.rememberSecrets} onChange={(event) => setDraft({ ...draft, rememberSecrets: event.target.checked })} />
            Lưu mật khẩu / token trên máy này (localStorage)
          </label>
          <div className="modal-actions" style={{ marginBottom: 8 }}>
            <button className="button button-muted compact" onClick={handleExportJson}><Download size={14} /> Copy JSON</button>
            <button className="button button-muted compact" onClick={() => setShowImport((v) => !v)}><Upload size={14} /> Nhập JSON</button>
            <button className="button button-muted compact" onClick={() => { navigator.clipboard?.writeText(draft.prefix).then(() => notify('Đã copy prefix')) }}><Copy size={14} /> Copy Prefix</button>
          </div>
          {showImport && (
            <div style={{ marginBottom: 10 }}>
              <textarea rows={4} value={importText} onChange={(e) => setImportText(e.target.value)} placeholder='Dán JSON từ ESP32 / Web / Android...' style={{ width: '100%', background: '#0f172a', color: '#e2e8f0', border: '1px solid #334155', borderRadius: 10, padding: 8, fontFamily: 'monospace', fontSize: 12 }} />
              <button className="button button-primary compact" style={{ marginTop: 6 }} onClick={handleImportJson}>Áp dụng JSON</button>
            </div>
          )}
          <div className="modal-actions"><button className="button button-primary grow" onClick={saveAndConnect}><Check size={16} /> Lưu & Kết nối</button><button className="button button-muted" onClick={() => { disconnect(); setModalOpen(false) }}>Ngắt</button></div>
        </section>
      </div>}

      {toast && <div className={`toast ${toast.error ? 'toast-error' : ''}`} role="status">{toast.error ? <X size={15} /> : <Check size={15} />}{toast.text}</div>}
    </div>
  )
}

function Panel({ title, icon: Icon, trailing, className = '', children }: {
  title: string
  icon: LucideIcon
  trailing?: React.ReactNode
  className?: string
  children: ReactNode
}) {
  return <section className={`panel ${className}`}>
    <div className="panel-heading"><h2><Icon size={17} />{title}</h2>{trailing}</div>
    {children}
  </section>
}

function TelemetryCard({ label, value, icon: Icon, mono = false }: { label: string; value: string; icon: LucideIcon; mono?: boolean }) {
  return <div className="telemetry-card"><div className="telemetry-label"><Icon size={13} />{label}</div><strong className={mono ? 'mono' : ''} title={value}>{value}</strong></div>
}

function DriveButton({ className, icon: Icon, label, action, sendCommand, duration }: {
  className: string
  icon: LucideIcon
  label: string
  action: string
  sendCommand: (command: Record<string, unknown>) => boolean
  duration: string
}) {
  return <button className={`drive-button ${className}`} onClick={() => sendCommand({ cmd: 'chassis', action, duration_ms: action === 'stop' ? 0 : Number.parseInt(duration, 10) })}><Icon size={20} /><span>{label}</span></button>
}

function ActionButton({ icon: Icon, label, tone = '', onClick }: { icon?: LucideIcon; label: string; tone?: string; onClick: () => void }) {
  return <button className={`action-button ${tone}`} onClick={onClick}>{Icon && <Icon size={15} />}{label}</button>
}

function VolumeControl({ volume, onChange, onCommit }: { volume: number; onChange: (value: number) => void; onCommit: (value: number) => void }) {
  return <div className="volume-control">
    <div><span><Volume2 size={15} /> Âm lượng</span><strong>{volume}%</strong></div>
    <input type="range" min="0" max="100" value={volume} aria-label="Âm lượng"
      onChange={(event) => onChange(Number(event.target.value))}
      onPointerUp={(event) => onCommit(Number(event.currentTarget.value))}
      onKeyUp={(event) => onCommit(Number(event.currentTarget.value))} />
  </div>
}

export default App
