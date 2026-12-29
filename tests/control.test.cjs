// Run with node --test tests/control.test.cjs. No phone or credentials required.
const test = require('node:test')
const assert = require('node:assert/strict')
const protocol = require('../miniprogram/utils/protocol')

let page
global.Page = config => { page = config }
require('../miniprogram/pages/control/index')
delete global.Page

function control() {
  return { ...page, data: { ...page.data }, setData(values) { Object.assign(this.data, values) } }
}

test('all display choices round trip, including the glass clock and zero border', () => {
  assert.equal(page.data.faces[4], '透明时钟')
  for (let face = 0; face <= 4; ++face) {
    for (let inset = 0; inset <= 10; ++inset) {
      assert.deepEqual([...new Uint8Array(protocol.encodeDisplay(face, inset))], [19, face, inset])
      assert.deepEqual(protocol.decodeDisplay(Uint8Array.of(1, face, inset).buffer), { face, inset })
    }
  }
  for (const pair of [[5, 2], [-1, 2], [1, 11], [1, 1.5]]) {
    assert.throws(() => protocol.encodeDisplay(...pair))
  }
  for (const data of [[1, 4], [2, 0, 0], [1, 5, 1], [1, 0, 11]]) {
    assert.throws(() => protocol.decodeDisplay(Uint8Array.from(data).buffer))
  }
})

test('reopening reconnects only to the saved tank and restores its display settings', async () => {
  const ui = control()
  ui.lastTank = 'last-device'
  const calls = []
  ui.ble = {
    deviceId: ui.lastTank,
    canSetDisplay: true,
    async connect(id, options) {
      calls.push([id, options])
      return { scenes: [{ id: 4, seconds: 15 }], mode: 4, wifi: 2 }
    },
    async getLocation() { return { city: 1 } },
    async getDisplay() { return { face: 4, inset: 0 } },
    async disconnect() {}
  }
  ui.visible = true
  await ui.reconnect()
  assert.deepEqual(calls, [['last-device', { reconnect: true }]])
  assert.equal(ui.data.connected, true)
  assert.equal(ui.data.face, 4)
  assert.equal(ui.data.inset, 0)
  await ui.disconnect()
  assert.equal(ui.canReconnect(), false)
  ui.ble.canSetDisplay = false
  await ui.connectLastTank()
  assert.equal(ui.data.connected, true)
  assert.equal(ui.data.canSetDisplay, false)
})

test('an open network with the same name cannot claim the connected indicator', async () => {
  const ui = control()
  const network = { name: 'Cafe', saved: true, rssi: -50 }
  ui.ble = {
    async scanNetworks() {
      return [
        { ...network, secure: false, connected: false },
        { ...network, secure: true, connected: true }
      ]
    },
    async getStatus() { return { mode: 0, wifi: 2 } },
    async getCurrentWifi() { return network.name }
  }
  await ui.loadNetworks()
  assert.equal(ui.data.wifiIndex, 1)
  assert.match(ui.data.wifiOptions[1], /开放/)
  assert.doesNotMatch(ui.data.wifiOptions[1], /已连接/)
  assert.match(ui.data.wifiOptions[2], /已连接/)
  assert.equal(ui.wifiSelection(0).wifiSelectedConnected, false)
  assert.equal(ui.wifiSelection(1).wifiSelectedConnected, true)
})

test('saved Wi-Fi reuse sends the SSID and security flag only', () => {
  for (const secure of [true, false]) {
    const packets = protocol.wifiPackets('Cafe', 'unused-input', secure)
    assert.deepEqual(packets.map(buffer => [...new Uint8Array(buffer)]), [
      [1, 4, 0], [2, 0, 67, 97, 102, 101], [6, Number(secure)]
    ])
  }
})

test('daily times use local minutes and reject invalid or ambiguous schedules', () => {
  assert.deepEqual([...new Uint8Array(protocol.encodeSchedule(true, '23:59', '00:00'))],
    [20, 1, 159, 5, 0, 0])
  for (const time of ['24:00', '12:60', '8:05', '08:00', '']) {
    assert.throws(() => protocol.encodeSchedule(true, time, '08:00'))
  }
  assert.throws(() => protocol.decodeSchedule(Uint8Array.of(1, 1, 0, 0, 160, 5, 1).buffer))
  assert.throws(() => protocol.decodeSchedule(new ArrayBuffer(6)))
})

test('a saved overnight schedule is read back from the tank and can be disabled', async () => {
  const ui = control()
  let saved = { enabled: true, on: '22:00', off: '06:00', synced: true }
  ui.ble = {
    deviceId: 'tank', canSchedule: true,
    async connect() { return { scenes: [{ id: 4, seconds: 15 }], mode: 4, wifi: 2 } },
    async getLocation() { return { city: 1 } },
    async getSchedule() { return saved },
    async submit([packet]) {
      const [cmd, ...fields] = new Uint8Array(packet)
      assert.equal(cmd, 20)
      saved = protocol.decodeSchedule(Uint8Array.of(1, ...fields, 1).buffer)
      return { mode: 4, wifi: 2 }
    }
  }
  ui.lastTank = 'tank'
  global.wx = { showToast() {} }
  try {
    await ui.openTank('tank')
    assert.deepEqual(ui.data.schedule, saved)
    ui.editSchedule({ currentTarget: { dataset: { field: 'off' } }, detail: { value: '06:30' } })
    assert.equal(ui.data.scheduleDirty, true)
    await ui.saveSchedule()
    assert.equal(saved.off, '06:30')
    assert.equal(ui.data.scheduleDirty, false)
    ui.editSchedule({ currentTarget: { dataset: { field: 'enabled' } }, detail: { value: false } })
    await ui.saveSchedule()
    assert.equal(saved.enabled, false)
    assert.equal(saved.on, '22:00')
    assert.equal(saved.off, '06:30')
  } finally {
    delete global.wx
  }
})
