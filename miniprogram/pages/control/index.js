const { AquariumBle, delay } = require('../../utils/ble')
const protocol = require('../../utils/protocol')
const { regions, cities, groups } = require('../../utils/weather_cities')

const sceneNames = ['', '水草缸', '沉木缸', '斗鱼', '时钟', '天气']
const allScenes = [1, 3, 4, 5, 2].map(id => ({ id, name: sceneNames[id] }))
const wifiLabels = ['未配网', '正在连接 Wi-Fi', 'Wi-Fi 已联网', '配网失败，请检查名称和密码', 'Wi-Fi 已断开']

Page({
  data: {
    connected: false, busy: false, scanning: false, devices: [], hint: '',
    wifiText: '未连接鱼缸', wifiOnline: false, ssid: '', password: '',
    wifiSearch: false, wifiSearching: false, wifiOptions: [], wifiIndex: -1, wifiManual: false, wifiSecure: true,
    sceneChoices: allScenes, scenes: [], mode: 0,
    regions, region: 0, cityNames: groups[0].map(city => city.name), cityIndex: 1, city: 1,
    latitude: cities[1].latitude, longitude: cities[1].longitude, utcMinutes: '480'
  },

  onLoad() {
    this.ble = new AquariumBle(() => this.setData({ connected: false, wifiOnline: false, wifiText: '蓝牙已断开', password: '' }))
    this.fillScenes([{ id: 1, seconds: 30 }, { id: 3, seconds: 30 }, { id: 4, seconds: 15 }, { id: 5, seconds: 15 }])
  },

  onUnload() {
    clearTimeout(this.scanTimer)
    this.ble.close()
  },

  wifiStatus(state) {
    this.setData({ wifiText: wifiLabels[state.wifi] || '状态未知', wifiOnline: state.wifi === 2, mode: state.mode })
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
      this.setData({ hint: message })
    } finally {
      this.setData({ busy: false })
    }
  },

  scan() {
    return this.run(async () => {
      clearTimeout(this.scanTimer)
      this.setData({ scanning: true, devices: [] })
      try {
        await this.ble.scan(device => {
          const devices = this.data.devices.slice()
          const item = { id: device.deviceId, name: device.name || device.localName || 'CyberTank WiFi', rssi: device.RSSI }
          const index = devices.findIndex(entry => entry.id === item.id)
          if (index < 0) devices.push(item)
          else devices[index] = item
          this.setData({ devices })
        })
        this.scanTimer = setTimeout(() => {
          this.ble.stopScan()
          this.setData({ scanning: false })
        }, 12000)
      } catch (error) {
        this.setData({ scanning: false })
        throw error
      }
    })
  },

  connect(event) {
    return this.run(async () => {
      clearTimeout(this.scanTimer)
      this.setData({ scanning: false, hint: '如手机弹出配对界面，请输入鱼缸屏幕上的六位配对码' })
      const state = await this.ble.connect(event.currentTarget.dataset.id)
      const location = await this.ble.getLocation()
      this.fillScenes(state.scenes)
      this.wifiStatus(state)
      const city = cities[location.city] || cities[0]
      this.setData({
        connected: true, hint: '', ...this.citySelection(city),
        latitude: String(location.latitude), longitude: String(location.longitude),
        utcMinutes: String(location.utcMinutes),
        wifiSearch: this.ble.canScanWifi, wifiManual: !this.ble.canScanWifi,
        wifiOptions: [], wifiIndex: -1, ssid: '', password: '', wifiSecure: true
      })
      if (this.ble.canScanWifi) await this.loadNetworks()
    })
  },

  disconnect() {
    return this.run(async () => {
      await this.ble.disconnect()
      this.setData({ connected: false, wifiOnline: false, wifiText: '未连接鱼缸', password: '' })
    })
  },

  refresh() {
    return this.run(async () => this.wifiStatus(await this.ble.getStatus()))
  },

  input(event) {
    this.setData({ [event.currentTarget.dataset.name]: event.detail.value })
  },

  async loadNetworks() {
    this.wifiNetworks = []
    this.setData({
      wifiSearching: true, wifiOptions: [], wifiIndex: -1, wifiManual: false, ssid: '', password: ''
    })
    try {
      this.wifiNetworks = await this.ble.scanNetworks()
      this.setData({
        wifiOptions: this.wifiNetworks.length ? ['选择附近的 Wi-Fi', ...this.wifiNetworks.map(
          item => item.name + '  ' + item.rssi + ' dBm' + (item.secure ? '' : ' · 开放')
        )] : [],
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
    const wifiIndex = Number(event.detail.value) - 1
    const selected = this.wifiNetworks[wifiIndex]
    this.setData({ wifiIndex, wifiManual: false, wifiSecure: selected?.secure ?? true, password: '', hint: '' })
  },

  enterWifiManually() {
    this.setData({ wifiManual: true, wifiIndex: -1, ssid: '', password: '' })
  },

  provision() {
    return this.run(async () => {
      const selected = this.wifiNetworks?.[this.data.wifiIndex]
      if (!this.data.wifiManual && !selected) throw new Error('请先选择 Wi-Fi')
      if (selected?.secure && !this.data.password) throw new Error('请输入所选 Wi-Fi 的密码')
      const ssid = selected ? selected.ssid : this.data.ssid
      const packets = protocol.wifiPackets(ssid, this.data.password)
      const state = await this.ble.submit(packets)
      this.setData({ password: '' })
      this.wifiStatus(state)
      for (let attempt = 0; attempt < 17; ++attempt) {
        await delay(2000)
        const current = await this.ble.getStatus()
        this.wifiStatus(current)
        if (current.wifi === 2 || current.wifi === 3) return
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
