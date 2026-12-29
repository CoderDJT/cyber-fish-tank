const protocol = require('./protocol')

const api = (name, args = {}) => new Promise((resolve, reject) => {
  wx[name]({ ...args, success: resolve, fail: reject })
})

const delay = (ms) => new Promise(resolve => setTimeout(resolve, ms))
const uuidKey = value => String(value).replace(/-/g, '').toUpperCase()
const sameUuid = (a, b) => uuidKey(a) === uuidKey(b)
const tankNames = new Set(['cybertank wifi', 'cybertank', 'cybertk'])

function isTank(device) {
  return device?.deviceId && (
    [device.localName, device.name].some(name => tankNames.has(String(name || '').trim().toLowerCase())) ||
    (device.advertisServiceUUIDs || []).some(uuid => sameUuid(uuid, protocol.service))
  )
}

class AquariumBle {
  constructor(onDisconnect) {
    this.closed = false
    this.deviceId = null
    this.serviceId = null
    this.canScanWifi = false
    this.canReadCurrentWifi = false
    this.canSetDisplay = false
    this.canSchedule = false
    this.pending = null
    this.valueListener = (event) => {
      if (this.pending && event.deviceId === this.deviceId &&
          sameUuid(event.characteristicId, this.pending.id)) {
        this.pending.complete(null, event.value)
      }
    }
    this.connectionListener = ({ deviceId, connected }) => {
      if (deviceId === this.deviceId && !connected) {
        this.deviceId = null
        this.serviceId = null
        this.canScanWifi = false
        this.canReadCurrentWifi = false
        this.canSetDisplay = false
        this.canSchedule = false
        if (this.pending) this.pending.complete(new Error('蓝牙连接已断开'))
        onDisconnect()
      }
    }
    wx.onBLECharacteristicValueChange(this.valueListener)
    wx.onBLEConnectionStateChange(this.connectionListener)
  }

  async scan(onDevice, lastTank) {
    await api('openBluetoothAdapter', { mode: 'central' })
    await this.stopScan()
    if (this.closed) return
    const listener = ({ devices }) => {
      for (const device of devices || []) {
        if (isTank(device)) onDevice(device)
      }
    }
    this.deviceListener = listener
    wx.onBluetoothDeviceFound(listener)
    try {
      // Some phones report the name without the service UUID, or vice versa.
      // Match either advertisement field after discovery.
      await api('startBluetoothDevicesDiscovery', { allowDuplicatesKey: true, interval: 350 })
    } catch (error) {
      await this.stopScan()
      throw error
    }
    // An already connected device may not advertise until it disconnects.
    api('getConnectedBluetoothDevices', { services: [protocol.service] }).then(({ devices }) => {
      if (this.deviceListener !== listener) return
      for (const device of devices || []) {
        if (isTank(device) || (lastTank && device.deviceId === lastTank)) onDevice(device)
      }
    }).catch(() => {})
  }

  async stopScan() {
    if (!this.deviceListener) return
    wx.offBluetoothDeviceFound(this.deviceListener)
    this.deviceListener = null
    await api('stopBluetoothDevicesDiscovery').catch(() => {})
  }

  async connect(deviceId, { reconnect = false } = {}) {
    await api('openBluetoothAdapter', { mode: 'central' })
    await this.stopScan()
    await this.disconnect()
    if (this.closed) throw new Error('蓝牙页面已关闭')
    try {
      await api('createBLEConnection', { deviceId, timeout: reconnect ? 6500 : 10000 })
    } catch (error) {
      // WeChat may keep the existing link while reopening a mini program.
      if (!/already connect/i.test(error.errMsg || '')) throw error
    }
    if (this.closed) {
      await api('closeBLEConnection', { deviceId }).catch(() => {})
      throw new Error('蓝牙页面已关闭')
    }
    this.deviceId = deviceId
    try {
      const { services } = await api('getBLEDeviceServices', { deviceId })
      const service = services.find(item => sameUuid(item.uuid, protocol.service))
      if (!service) throw new Error('设备没有联网版服务')
      this.serviceId = service.uuid
      const { characteristics } = await api('getBLEDeviceCharacteristics', { deviceId, serviceId: service.uuid })
      if (![protocol.command, protocol.status, protocol.location].every(id => characteristics.some(item => sameUuid(item.uuid, id)))) {
        throw new Error('设备的蓝牙服务版本不匹配')
      }
      this.canScanWifi = characteristics.some(item => sameUuid(item.uuid, protocol.wifiScan))
      this.canReadCurrentWifi = characteristics.some(item => sameUuid(item.uuid, protocol.wifiCurrent))
      this.canSetDisplay = characteristics.some(item => sameUuid(item.uuid, protocol.display))
      this.canSchedule = characteristics.some(item => sameUuid(item.uuid, protocol.schedule))
      const end = Date.now() + (reconnect ? 12000 : 35000)
      for (;;) {
        try {
          return await this.getStatus()
        } catch (error) {
          if (!this.deviceId || Date.now() >= end) throw error
          await delay(800)
        }
      }
    } catch (error) {
      await this.disconnect()
      throw error
    }
  }

  async disconnect() {
    const deviceId = this.deviceId
    this.deviceId = null
    this.serviceId = null
    this.canScanWifi = false
    this.canReadCurrentWifi = false
    this.canSetDisplay = false
    this.canSchedule = false
    if (this.pending) this.pending.complete(new Error('蓝牙连接已关闭'))
    if (deviceId) await api('closeBLEConnection', { deviceId }).catch(() => {})
  }

  args(id) {
    if (!this.deviceId || !this.serviceId) throw new Error('请先连接鱼缸')
    return { deviceId: this.deviceId, serviceId: this.serviceId, characteristicId: id }
  }

  read(id) {
    const args = this.args(id)
    if (this.pending) throw new Error('请等待上一次读取完成')
    return new Promise((resolve, reject) => {
      const complete = (error, value) => {
        if (!this.pending || this.pending.complete !== complete) return
        clearTimeout(timer)
        this.pending = null
        if (error) reject(error)
        else resolve(value)
      }
      const timer = setTimeout(() => complete(new Error('读取超时，请检查蓝牙配对是否完成')), 4500)
      this.pending = { id, complete }
      api('readBLECharacteristicValue', args).then(({ value }) => {
        if (value instanceof ArrayBuffer) complete(null, value)
      }, complete)
    })
  }

  async getStatus() {
    return protocol.decodeStatus(await this.read(protocol.status))
  }

  async getLocation() {
    return protocol.decodeLocation(await this.read(protocol.location))
  }

  async getDisplay() {
    return protocol.decodeDisplay(await this.read(protocol.display))
  }

  async getSchedule() {
    return protocol.decodeSchedule(await this.read(protocol.schedule))
  }

  write(value) {
    return api('writeBLECharacteristicValue', { ...this.args(protocol.command), value, writeType: 'write' })
  }

  async scanNetworks() {
    if (!this.canScanWifi) throw new Error('此固件支持手动填写 Wi-Fi')
    const scan = this.canReadCurrentWifi ? [4, 1] : [4]
    await this.submit([Uint8Array.from(scan).buffer])
    const deadline = Date.now() + 35000
    let results = protocol.decodeWifiScan(await this.read(protocol.wifiScan))
    while (results.state === 1 && Date.now() < deadline) {
      await delay(500)
      results = protocol.decodeWifiScan(await this.read(protocol.wifiScan))
    }
    if (results.state !== 2) throw new Error('Wi-Fi 搜索未完成，请重试或手动填写')
    const networks = []
    for (let index = 0; index < results.count; index++) {
      let ssid
      let accessPoint
      for (let offset = 0; !ssid || offset < ssid.length;) {
        await this.write(Uint8Array.of(5, index, offset).buffer)
        const part = protocol.decodeWifiScan(await this.read(protocol.wifiScan))
        if (part.index !== index || part.offset !== offset || !part.bytes || (ssid && part.length !== ssid.length)) {
          throw new Error('Wi-Fi 搜索结果已变化，请重新搜索')
        }
        if (!ssid) {
          ssid = new Uint8Array(part.length)
          accessPoint = { rssi: part.rssi, secure: part.secure, saved: part.saved, connected: part.connected }
        }
        ssid.set(part.bytes, offset)
        offset += part.bytes.length
      }
      networks.push({ ...accessPoint, ssid, name: protocol.wifiNetworkName(ssid) })
    }
    return networks
  }

  async getCurrentWifi() {
    if (!this.canReadCurrentWifi) return ''
    let ssid
    for (let offset = 0; !ssid || offset < ssid.length;) {
      await this.write(Uint8Array.of(7, offset).buffer)
      const part = protocol.decodeCurrentWifi(await this.read(protocol.wifiCurrent))
      if (!part.length || part.offset !== offset || (ssid && part.length !== ssid.length)) return ''
      if (!ssid) ssid = new Uint8Array(part.length)
      ssid.set(part.bytes, offset)
      offset += part.bytes.length
    }
    return protocol.wifiNetworkName(ssid)
  }

  async submit(packets) {
    for (const value of packets) {
      await this.write(value)
    }
    const state = await this.getStatus()
    if (state.result) throw new Error(['', '设置无效，请检查输入', '设备保存失败', '设备的 Wi-Fi 服务不可用', '此网络的保存信息已变更，请重新搜索'][state.result] || '设备拒绝了设置')
    return state
  }

  async close() {
    this.closed = true
    wx.offBLECharacteristicValueChange(this.valueListener)
    wx.offBLEConnectionStateChange(this.connectionListener)
    await this.stopScan()
    await this.disconnect()
  }
}

module.exports = { AquariumBle, delay }
