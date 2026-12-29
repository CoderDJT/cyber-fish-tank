const service = '7FAB1001-7B15-47E2-A563-2939E2B51A40'
const command = '7FAB1002-7B15-47E2-A563-2939E2B51A40'
const status = '7FAB1003-7B15-47E2-A563-2939E2B51A40'
const location = '7FAB1004-7B15-47E2-A563-2939E2B51A40'
const wifiScan = '7FAB1005-7B15-47E2-A563-2939E2B51A40'
const wifiCurrent = '7FAB1006-7B15-47E2-A563-2939E2B51A40'
const display = '7FAB1007-7B15-47E2-A563-2939E2B51A40'
const schedule = '7FAB1008-7B15-47E2-A563-2939E2B51A40'

function minutes(time) {
  if (typeof time !== 'string' || !/^([01]\d|2[0-3]):[0-5]\d$/.test(time)) throw new Error('请设置有效的开关机时间')
  return Number(time.slice(0, 2)) * 60 + Number(time.slice(3))
}

function encodeSchedule(enabled, on, off) {
  if (typeof enabled !== 'boolean') throw new Error('定时开关状态无效')
  const start = minutes(on)
  const end = minutes(off)
  if (start === end) throw new Error('开机和关机时间不能相同')
  const packet = new DataView(new ArrayBuffer(6))
  packet.setUint8(0, 20)
  packet.setUint8(1, Number(enabled))
  packet.setUint16(2, start, true)
  packet.setUint16(4, end, true)
  return packet.buffer
}

function decodeSchedule(buffer) {
  const view = new DataView(buffer)
  if (view.byteLength !== 7 || view.getUint8(0) !== 1 || view.getUint8(1) > 1 || view.getUint8(6) > 1) {
    throw new Error('定时设置数据无效')
  }
  const start = view.getUint16(2, true)
  const end = view.getUint16(4, true)
  if (start >= 1440 || end >= 1440 || start === end) throw new Error('定时设置时间无效')
  const pad = n => String(n).padStart(2, '0')
  const format = n => pad(Math.floor(n / 60)) + ':' + pad(n % 60)
  return { enabled: !!view.getUint8(1), on: format(start), off: format(end), synced: !!view.getUint8(6) }
}

function encodeDisplay(face, inset) {
  if (!Number.isInteger(face) || face < 0 || face > 4 ||
      !Number.isInteger(inset) || inset < 0 || inset > 10) throw new Error('表盘或黑边宽度无效')
  return Uint8Array.of(19, face, inset).buffer
}

function decodeDisplay(buffer) {
  const values = new Uint8Array(buffer)
  if (values.length !== 3 || values[0] !== 1 || values[1] > 4 || values[2] > 10) {
    throw new Error('显示设置数据无效')
  }
  return { face: values[1], inset: values[2] }
}

function utf8(text) {
  const out = []
  for (const symbol of text) {
    const point = symbol.codePointAt(0)
    if (point <= 0x7f) out.push(point)
    else if (point <= 0x7ff) out.push(0xc0 | (point >> 6), 0x80 | (point & 0x3f))
    else if (point <= 0xffff) out.push(0xe0 | (point >> 12), 0x80 | ((point >> 6) & 0x3f), 0x80 | (point & 0x3f))
    else out.push(0xf0 | (point >> 18), 0x80 | ((point >> 12) & 0x3f), 0x80 | ((point >> 6) & 0x3f), 0x80 | (point & 0x3f))
  }
  return Uint8Array.from(out)
}

function wifiPackets(ssid, password, savedSecurity) {
  const name = ssid instanceof Uint8Array ? ssid : utf8(ssid)
  const useSaved = typeof savedSecurity === 'boolean'
  const key = useSaved ? new Uint8Array(0) : utf8(password)
  if (!name.length || name.length > 32 || name.includes(0)) throw new Error('Wi-Fi 名称需为 1–32 字节')
  if ((key.length && key.length < 8) || key.length > 63 || key.includes(0)) throw new Error('Wi-Fi 密码需为 8–63 字节，开放网络可留空')
  const data = Uint8Array.from([...name, ...key])
  const packets = [Uint8Array.of(1, name.length, key.length).buffer]
  for (let offset = 0; offset < data.length; offset += 18) {
    packets.push(Uint8Array.of(2, offset, ...data.subarray(offset, offset + 18)).buffer)
  }
  packets.push(useSaved ? Uint8Array.of(6, Number(savedSecurity)).buffer : Uint8Array.of(3).buffer)
  return packets
}

function decodeWifiScan(buffer) {
  const view = new DataView(buffer)
  if (view.byteLength < 5 || view.byteLength > 20 || view.getUint8(0) !== 1) {
    throw new Error('Wi-Fi 搜索数据无效')
  }
  const state = view.getUint8(1)
  const count = view.getUint8(2)
  const index = view.getUint8(3)
  const offset = view.getUint8(4)
  if (state > 3 || count > 16) throw new Error('Wi-Fi 搜索状态无效')
  if (view.byteLength === 5) return { state, count, index, offset }
  if (view.byteLength < 9 || state !== 2 || index >= count) throw new Error('Wi-Fi 网络数据无效')
  const length = view.getUint8(5)
  const bytes = new Uint8Array(buffer, 8)
  if (length > 32 || offset >= length || bytes.length !== Math.min(12, length - offset)) {
    throw new Error('Wi-Fi 名称数据无效')
  }
  const flags = view.getUint8(7)
  return {
    state, count, index, offset, length, bytes, rssi: view.getInt8(6),
    secure: !!(flags & 1), saved: !!(flags & 2), connected: !!(flags & 4)
  }
}

function decodeCurrentWifi(buffer) {
  const packet = new Uint8Array(buffer)
  if (packet.length < 3 || packet.length > 20 || packet[0] !== 1) throw new Error('当前网络数据无效')
  const [, length, offset] = packet
  const bytes = packet.subarray(3)
  if (length > 32 || offset > 31 || bytes.length !== Math.min(17, Math.max(0, length - offset))) {
    throw new Error('当前网络名称数据无效')
  }
  return { length, offset, bytes }
}

function wifiNetworkName(ssid) {
  try {
    return decodeURIComponent(Array.from(ssid, byte => '%' + byte.toString(16).padStart(2, '0')).join(''))
  } catch {
    return Array.from(ssid, byte => byte >= 32 && byte <= 126 ? String.fromCharCode(byte) : '�').join('')
  }
}

function encodePlaylist(scenes) {
  if (!scenes.length || scenes.length > 5) throw new Error('至少选择一个画面')
  const ids = new Set()
  const packet = new DataView(new ArrayBuffer(2 + 3 * scenes.length))
  packet.setUint8(0, 16)
  packet.setUint8(1, scenes.length)
  scenes.forEach(({ id, seconds }, index) => {
    const duration = Number(seconds)
    if (!Number.isInteger(id) || id < 1 || id > 5 || ids.has(id)) throw new Error('画面列表有重复或无效项目')
    if (!Number.isInteger(duration) || duration < 5 || duration > 900) throw new Error('每个画面需要设置 5–900 秒')
    ids.add(id)
    packet.setUint8(2 + 3 * index, id)
    packet.setUint16(3 + 3 * index, duration, true)
  })
  return packet.buffer
}

function encodeView(id) {
  if (!Number.isInteger(id) || id < 0 || id > 5) throw new Error('画面无效')
  return Uint8Array.of(17, id).buffer
}

function encodeLocation({ latitude, longitude, utcMinutes, city }) {
  if (latitude === '' || longitude === '' || utcMinutes === '') throw new Error('请填写坐标和 UTC 时差')
  const lat = Number(latitude)
  const lon = Number(longitude)
  const zone = Number(utcMinutes)
  if (!Number.isFinite(lat) || Math.abs(lat) > 90 || !Number.isFinite(lon) || Math.abs(lon) > 180) {
    throw new Error('纬度范围是 −90 到 90，经度范围是 −180 到 180')
  }
  if (!Number.isInteger(zone) || zone < -720 || zone > 840) throw new Error('UTC 时差请输入 −720 到 840 分钟')
  const packet = new DataView(new ArrayBuffer(12))
  packet.setUint8(0, 18)
  packet.setInt32(1, Math.round(lat * 10000), true)
  packet.setInt32(5, Math.round(lon * 10000), true)
  packet.setInt16(9, zone, true)
  packet.setUint8(11, city)
  return packet.buffer
}

function decodeStatus(buffer) {
  const view = new DataView(buffer)
  if (view.byteLength < 5 || view.getUint8(0) !== 1) throw new Error('固件协议版本不匹配')
  const count = view.getUint8(4)
  if (!count || count > 5 || view.byteLength !== 5 + 3 * count) throw new Error('轮播数据无效')
  const scenes = Array.from({ length: count }, (_, index) => ({
    id: view.getUint8(5 + 3 * index),
    seconds: view.getUint16(6 + 3 * index, true)
  }))
  return { result: view.getUint8(1), wifi: view.getUint8(2), mode: view.getUint8(3), scenes }
}

function decodeLocation(buffer) {
  const view = new DataView(buffer)
  if (view.byteLength !== 13 || view.getUint8(0) !== 1) throw new Error('天气位置数据无效')
  return {
    latitude: view.getInt32(1, true) / 10000,
    longitude: view.getInt32(5, true) / 10000,
    utcMinutes: view.getInt16(9, true),
    city: view.getUint8(11),
    hasWeather: !!view.getUint8(12)
  }
}

module.exports = {
  service, command, status, location, wifiScan, wifiCurrent, wifiPackets, decodeWifiScan, decodeCurrentWifi, wifiNetworkName,
  encodePlaylist, encodeView, encodeLocation, decodeStatus, decodeLocation, display, encodeDisplay, decodeDisplay,
  schedule, encodeSchedule, decodeSchedule
}
