const { AquariumBle, delay } = require('../../utils/ble')
const protocol = require('../../utils/protocol')
const { regions, cities, groups } = require('../../utils/weather_cities')

const sceneNames = ['', '水草缸', '沉木缸', '斗鱼', '时钟', '天气']
const allScenes = [1, 3, 4, 5, 2].map(id => ({ id, name: sceneNames[id] }))
const wifiLabels = ['未配网', '正在连接 Wi-Fi', 'Wi-Fi 已联网', '配网失败，请检查名称和密码', 'Wi-Fi 已断开']
const lastTankKey = 'aquarium.lastDeviceId'
const reconnectDelays = [1500, 4000, 8000]

function scanProblem(error) {
  const platform = wx.getDeviceInfo?.().platform
  const system = wx.getSystemSetting?.() || {}
  const permission = wx.getAppAuthorizeSetting?.() || {}
  if (platform === 'devtools') return '请用手机微信打开真机预览，在手机上搜索鱼缸'
  if (system.bluetoothEnabled === false) return '请在手机设置中打开蓝牙'
  if (permission.bluetoothAuthorized === 'denied') return '请在手机设置中允许微信使用蓝牙或附近设备'
  if (platform === 'android' && (system.locationEnabled === false || error?.errCode === 1509008)) {
    return '请打开手机定位，并检查微信的附近设备和位置权限，然后重新搜索'
  }
  if (error) return error.errMsg || error.message || '蓝牙搜索启动失败，请检查微信的蓝牙权限'
  return '未找到鱼缸，请靠近鱼缸，并确认微信的蓝牙权限已打开，再重新搜索'
}

Page({
  data: {
    connected: false, busy: false, scanning: false, devices: [], hint: '', reconnecting: false, hasLastTank: false,
    wifiText: '未连接鱼缸', wifiOnline: false, wifiCurrentName: '', ssid: '', password: '',
    wifiSearch: false, wifiSearching: false, wifiOptions: [], wifiIndex: -1, wifiManual: false, wifiSecure: true,
    wifiSaved: false, wifiSelectedConnected: false, wifiUpdatePassword: false,
    sceneChoices: allScenes, scenes: [], mode: 0,
    canSetDisplay: false, faces: ['自动切换', '星轨霓虹', '落日飞驰', '深海指针', '透明时钟'], face: 0, inset: 2,
    schedule: null, scheduleDirty: false,
    regions, region: 0, cityNames: groups[0].map(city => city.name), cityIndex: 1, city: 1,
    latitude: cities[1].latitude, longitude: cities[1].longitude, utcMinutes: '480'
  },

  onLoad() {
    try {
      const saved = wx.getStorageSync(lastTankKey)
      this.lastTank = typeof saved === 'string' ? saved : ''
    } catch {
      this.lastTank = ''
    }
    this.retryIndex = 0
    this.setData({ hasLastTank: !!this.lastTank })
    this.ble = new AquariumBle(() => {
      if (this.unloaded) return
      this.setData({ connected: false, wifiOnline: false, wifiCurrentName: '', wifiText: '蓝牙已断开', password: '' })
      this.scheduleReconnect()
    })
    this.fillScenes([{ id: 1, seconds: 30 }, { id: 3, seconds: 30 }, { id: 4, seconds: 15 }, { id: 5, seconds: 15 }])
  },

  onShow() {
    this.visible = true
    this.autoPaused = false
    this.retryIndex = 0
    this.reconnect()
  },

  onHide() {
    this.visible = false
    this.cancelReconnect()
  },

  onUnload() {
    this.unloaded = true
    this.onHide()
    clearTimeout(this.scanTimer)
    this.ble.close()
  },

  canReconnect() {
    return this.visible && !this.unloaded && !!this.lastTank && !this.autoPaused &&
      !this.data.connected && !this.data.scanning
  },

  cancelReconnect() {
    clearTimeout(this.reconnectTimer)
    this.reconnectTimer = null
  },

  scheduleReconnect(delay = reconnectDelays[this.retryIndex]) {
    if (delay === undefined || !this.canReconnect() || this.reconnectTimer) return
    this.reconnectTimer = setTimeout(() => {
      this.reconnectTimer = null
      if (!this.canReconnect()) return
      if (this.data.busy) {
        this.scheduleReconnect(500)
        return
      }
      ++this.retryIndex
      this.reconnect()
    }, delay)
  },

  reconnect() {
    if (!this.canReconnect() || this.data.busy) return
    this.cancelReconnect()
    return this.run(async () => {
      this.setData({ reconnecting: true, hint: '正在连接上次的鱼缸' })
      try {
        await this.openTank(this.lastTank, true)
      } catch (error) {
        if (this.data.connected || error.errCode === 10001) throw error
        this.scheduleReconnect()
        throw new Error('暂时连不上上次的鱼缸，可重试或重新搜索')
      } finally {
        if (!this.unloaded) this.setData({ reconnecting: false })
      }
    })
  },

  connectLastTank() {
    this.autoPaused = false
    this.retryIndex = 0
    return this.reconnect()
  },

  wifiStatus(state) {
    const online = state.wifi === 2
    this.setData({
      wifiText: wifiLabels[state.wifi] || '状态未知', wifiOnline: online, mode: state.mode,
      wifiCurrentName: online ? this.data.wifiCurrentName : ''
    })
  },

  async refreshWifiStatus() {
    const state = await this.ble.getStatus()
    this.wifiStatus(state)
    if (state.wifi === 2) this.setData({ wifiCurrentName: await this.ble.getCurrentWifi() })
  },

  fillScenes(items) {
    const ids = items.map(scene => scene.id)
    this.setData({
      scenes: items.map(scene => ({ ...scene, name: sceneNames[scene.id] })),
      sceneChoices: allScenes.map(scene => ({ ...scene, selected: ids.includes(scene.id) }))
    })
  },

  async run(task) {
    if (this.data.busy) return
    this.setData({ busy: true, hint: '' })
    try {
      await task()
    } catch (error) {
      const message = error.errCode === 10001 ? '请打开手机蓝牙' : (error.message || error.errMsg || '操作失败，请重试')
      if (!this.unloaded) this.setData({ hint: message })
    } finally {
      if (!this.unloaded) this.setData({ busy: false })
    }
  },

  scan() {
    return this.run(async () => {
      this.autoPaused = true
      this.cancelReconnect()
      clearTimeout(this.scanTimer)
      this.setData({ scanning: true, devices: [] })
      try {
        await this.ble.scan(device => {
          const devices = this.data.devices.slice()
          const item = { id: device.deviceId, name: 'CyberTank WiFi', rssi: device.RSSI ?? null }
          const index = devices.findIndex(entry => entry.id === item.id)
          if (index < 0) devices.push(item)
          else devices[index] = item
          this.setData({ devices })
        }, this.lastTank)
        if (this.unloaded) return
        this.scanTimer = setTimeout(() => {
          this.ble.stopScan()
          this.setData({
            scanning: false,
            hint: this.data.devices.length ? '' : scanProblem()
          })
        }, 12000)
      } catch (error) {
        if (!this.unloaded) this.setData({ scanning: false, hint: scanProblem(error) })
      }
    })
  },

  async openTank(deviceId, reconnect = false) {
    let state, location, display, schedule = null
    try {
      state = await this.ble.connect(deviceId, { reconnect })
      location = await this.ble.getLocation()
      if (this.ble.canSetDisplay) display = await this.ble.getDisplay()
      if (this.ble.canSchedule) schedule = await this.ble.getSchedule()
    } catch (error) {
      await this.ble.disconnect()
      throw error
    }
    if (this.unloaded || this.ble.deviceId !== deviceId) return
    let remembered = true
    if (this.lastTank !== deviceId) {
      this.lastTank = deviceId
      try {
        wx.setStorageSync(lastTankKey, deviceId)
      } catch {
        remembered = false
      }
    }
    this.retryIndex = 0
    this.autoPaused = false
    this.fillScenes(state.scenes)
    this.wifiStatus(state)
    const city = cities[location.city] || cities[0]
    this.setData({
      connected: true, hasLastTank: true, hint: '', ...this.citySelection(city),
      canSetDisplay: !!display, ...display, schedule, scheduleDirty: false,
      latitude: String(location.latitude), longitude: String(location.longitude),
      utcMinutes: String(location.utcMinutes),
      wifiSearch: this.ble.canScanWifi, wifiManual: !this.ble.canScanWifi,
      wifiOptions: [], ssid: '', wifiCurrentName: '', ...this.wifiSelection(-1)
    })
    if (this.ble.canScanWifi) await this.loadNetworks()
    if (!remembered && !this.unloaded) this.setData({ hint: '鱼缸已连接，但未能保存下次自动连接所需的信息' })
  },

  connect(event) {
    const deviceId = event.currentTarget.dataset.id
    return this.run(async () => {
      clearTimeout(this.scanTimer)
      this.cancelReconnect()
      this.setData({ scanning: false, hint: '如手机弹出配对界面，请输入鱼缸屏幕上的六位配对码' })
      await this.openTank(deviceId)
    })
  },

  disconnect() {
    return this.run(async () => {
      this.autoPaused = true
      this.cancelReconnect()
      await this.ble.disconnect()
      this.setData({ connected: false, wifiOnline: false, wifiCurrentName: '', wifiText: '未连接鱼缸', password: '' })
    })
  },

  refresh() {
    return this.run(async () => {
      if (this.ble.canSchedule && !this.data.scheduleDirty) this.setData({ schedule: await this.ble.getSchedule() })
      if (this.ble.canScanWifi) await this.loadNetworks()
      else await this.refreshWifiStatus()
    })
  },

  editSchedule(event) {
    const field = event.currentTarget.dataset.field
    const schedule = { ...this.data.schedule, [field]: event.detail.value }
    this.setData({ schedule, scheduleDirty: true })
  },

  saveSchedule() {
    return this.run(async () => {
      const { enabled, on, off } = this.data.schedule
      const packet = protocol.encodeSchedule(enabled, on, off)
      this.wifiStatus(await this.ble.submit([packet]))
      const schedule = await this.ble.getSchedule()
      if (schedule.enabled !== enabled || schedule.on !== on || schedule.off !== off) {
        throw new Error('定时设置与设备不一致，请重新保存')
      }
      this.setData({ schedule, scheduleDirty: false })
      wx.showToast({ title: enabled ? '定时已保存' : '定时已关闭', icon: 'success' })
    })
  },

  input(event) {
    this.setData({ [event.currentTarget.dataset.name]: event.detail.value })
  },

  async loadNetworks() {
    this.wifiNetworks = []
    this.setData({
      wifiSearching: true, wifiOptions: [], wifiManual: false, ssid: '', ...this.wifiSelection(-1)
    })
    try {
      this.wifiNetworks = await this.ble.scanNetworks()
      await this.refreshWifiStatus()
      // The firmware matches both SSID bytes and security for same-name APs.
      const selected = this.wifiNetworks.findIndex(item => this.data.wifiOnline && item.connected)
      this.setData({
        wifiOptions: this.wifiNetworks.length ? ['选择附近的 Wi-Fi', ...this.wifiNetworks.map((item, index) => {
          const label = index === selected ? ' · 已连接' : item.saved ? ' · 已保存' : ''
          return item.name + (item.secure ? '' : ' · 开放') + label + '  ' + item.rssi + ' dBm'
        })] : [],
        ...this.wifiSelection(selected),
        wifiManual: this.wifiNetworks.length === 0,
        hint: this.wifiNetworks.length ? '' : '没有搜到可见的 2.4 GHz Wi-Fi，可以重试或手动填写'
      })
    } catch (error) {
      this.setData({ wifiManual: true })
      throw error
    } finally {
      this.setData({ wifiSearching: false })
    }
  },

  scanWifi() {
    return this.run(() => this.loadNetworks())
  },

  chooseWifi(event) {
    this.setData({ ...this.wifiSelection(Number(event.detail.value) - 1), wifiManual: false, hint: '' })
  },

  wifiSelection(index) {
    const network = this.wifiNetworks?.[index]
    return {
      wifiIndex: index, wifiSecure: network?.secure ?? true, wifiSaved: !!network?.saved,
      wifiSelectedConnected: this.data.wifiOnline && !!network?.connected,
      wifiUpdatePassword: false, password: ''
    }
  },

  updateWifiPassword() {
    this.setData({ wifiUpdatePassword: true, password: '' })
  },

  enterWifiManually() {
    this.setData({ ...this.wifiSelection(-1), wifiManual: true, ssid: '' })
  },

  provision() {
    return this.run(async () => {
      const selected = this.wifiNetworks?.[this.data.wifiIndex]
      if (!this.data.wifiManual && !selected) throw new Error('请先选择 Wi-Fi')
      const reuse = selected?.saved && !this.data.wifiUpdatePassword
      if (selected?.secure && !reuse && !this.data.password) throw new Error('请输入所选 Wi-Fi 的密码')
      const ssid = selected ? selected.ssid : this.data.ssid
      const packets = protocol.wifiPackets(ssid, this.data.password, reuse ? selected.secure : undefined)
      const state = await this.ble.submit(packets)
      this.setData({ password: '' })
      this.wifiStatus(state)
      for (let attempt = 0; attempt < 17; ++attempt) {
        await delay(2000)
        const current = await this.ble.getStatus()
        this.wifiStatus(current)
        if (current.wifi === 2) {
          if (this.ble.canScanWifi) await this.loadNetworks()
          return
        }
        if (current.wifi === 3) return
      }
      this.setData({ hint: '连接超时，可以刷新状态或检查 2.4 GHz Wi-Fi' })
    })
  },

  addRemove(event) {
    const id = Number(event.currentTarget.dataset.id)
    const items = this.data.scenes
    this.fillScenes(items.some(scene => scene.id === id) ? items.filter(scene => scene.id !== id) : [...items, { id, seconds: 30 }])
  },

  move(event) {
    const index = Number(event.currentTarget.dataset.index)
    const next = index + Number(event.currentTarget.dataset.step)
    const items = this.data.scenes.slice()
    if (next < 0 || next >= items.length) return
    const item = items.splice(index, 1)[0]
    items.splice(next, 0, item)
    this.fillScenes(items)
  },

  duration(event) {
    const index = Number(event.currentTarget.dataset.index)
    this.setData({ [`scenes[${index}].seconds`]: event.detail.value })
  },

  savePlaylist() {
    return this.run(async () => {
      const state = await this.ble.submit([protocol.encodePlaylist(this.data.scenes)])
      this.fillScenes(state.scenes)
      this.wifiStatus(state)
      wx.showToast({ title: '轮播已保存', icon: 'success' })
    })
  },

  show(event) {
    const id = Number(event.currentTarget.dataset.id)
    return this.run(async () => this.wifiStatus(await this.ble.submit([protocol.encodeView(id)])))
  },

  setDisplay(event) {
    const face = Number(event.currentTarget.dataset.face ?? this.data.face)
    const inset = Number(event.detail.value ?? this.data.inset)
    if (face === this.data.face && inset === this.data.inset) return
    return this.run(async () => {
      await this.ble.submit([protocol.encodeDisplay(face, inset)])
      this.setData({ face, inset })
      wx.showToast({ title: '显示设置已保存', icon: 'success' })
    })
  },

  citySelection(city) {
    const group = groups[city.region]
    return { city: city.id, region: city.region, cityIndex: group.indexOf(city), cityNames: group.map(item => item.name) }
  },

  selectCity(city) {
    const selection = this.citySelection(city)
    this.setData(city.id ? { ...selection, latitude: city.latitude, longitude: city.longitude, utcMinutes: '480' } : selection)
  },

  chooseRegion(event) {
    const region = Number(event.detail.value)
    this.selectCity(groups[region][0])
  },

  chooseCity(event) {
    this.selectCity(groups[this.data.region][Number(event.detail.value)])
  },

  saveLocation() {
    return this.run(async () => {
      const { latitude, longitude, utcMinutes, city } = this.data
      this.wifiStatus(await this.ble.submit([protocol.encodeLocation({ latitude, longitude, utcMinutes, city })]))
      wx.showToast({ title: '位置已保存', icon: 'success' })
    })
  }
})
