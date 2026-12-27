import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons as Commons
import "Protocol.js" as Protocol

// One session and one LAN queue across all monitors. The token never goes
// through a FileView, process argument or maintenance job log.
Item {
  id: root
  readonly property string script: decodeURIComponent(Qt.resolvedUrl("maintenance.sh").toString().slice(7))
  readonly property string stateHome: Quickshell.env("XDG_STATE_HOME") || Quickshell.env("HOME") + "/.local/state"
  readonly property alias storage: store
  property string device: ""
  property string ip: ""
  property string token: ""
  property bool online: false
  property bool suspended: false
  readonly property bool transmitting: send.active
  readonly property alias pluginUpdates: updater
  property Item usbOwner: null
  readonly property bool updatingPlugin: updater.state === "updating"
  readonly property bool usbBlocked: otaBusy || updatingPlugin || wifiBusy
  readonly property string wifiName: online ? Protocol.networkName(stateData.ssidHex) : ""
  readonly property bool wifiSupported: online && !!stateData.ssidHex
  property bool wifiPaused: false
  property var wifiRequest: null
  onWifiReadyChanged: if (!wifiReady) wifiRequest = null
  readonly property bool wifiBusy: !!wifiRequest || (send.active && isWifiAction(send.action))
  readonly property bool wifiReady: wifiSupported && sessionLocked === false && !locked && !pairing && !webRequest
    && !stateData.setup && !stateData.saveFailed && !suspended && !savingViews && !store.operation
    && !otaBusy && !ota.owner && !usbOwner && !updater.busy && updater.state !== "restart"
  function isWifiAction(action) { return action.op === "wifiOff" || action.op === "forgetNetwork" }
  function changeWifi(op) {
    if (!wifiReady || wifiBusy || !["wifiOff", "forgetNetwork"].includes(op)) return
    wifiRequest = {op, ssidHex: stateData.ssidHex}
    pump()
  }
  function wifiResult(e, action, success) {
    if (!success || e?.event !== "complete" || e.device !== device || e.wifiAction !== action.op) {
      if (e?.code === "access_revoked") return revoked()
      notice = "wifiUnconfirmed"
      enqueue("status")
      return
    }
    if (action.op === "forgetNetwork") {
      disassociate(device)
      notice = "networkForgotten"
      return
    }
    wifiPaused = true
    online = false
    queue = []
    queued = -1
    notice = ""
  }

  PluginUpdates {
    id: updater
    blocked: root.sessionLocked !== false || root.suspended || !!root.usbOwner || root.otaBusy || !!ota.owner || root.wifiBusy
    automatic: updatePreference.automatic
  }
  FileView {
    id: updatePreference
    path: store.stateReady ? root.stateHome + "/omavibetv/update-checks" : ""
    property bool automatic: false
    property bool ready: false
    property bool failed: false
    blockLoading: true
    blockWrites: true
    atomicWrites: true
    printErrors: false
    onLoaded: { automatic = text().trim() !== "off"; ready = true }
    onLoadFailed: error => {
      ready = error === FileViewError.FileNotFound
      automatic = ready
    }
    onSaveFailed: failed = true
  }
  readonly property bool autoChecks: updatePreference.automatic
  readonly property bool canSetAutoChecks: updatePreference.ready
  readonly property bool autoChecksFailed: updatePreference.failed
  function setAutoChecks(enabled) {
    if (!canSetAutoChecks || enabled === autoChecks) return
    updatePreference.failed = false
    updatePreference.setText(enabled ? "on\n" : "off\n")
    if (!updatePreference.failed) updatePreference.automatic = enabled
  }

  function sha256(value) { return typeof value === "string" && /^[a-f0-9]{64}$/.test(value) }
  function normalizeOtaCode(value) {
    return typeof value === "string" && /^[0-9A-Za-z -]{20,39}$/.test(value) ? value.replace(/[ -]/g, "").toUpperCase() : ""
  }
  function validOtaCode(value) { return /^[0-9A-HJKMNP-TV-Z]{20}$/.test(normalizeOtaCode(value)) }
  readonly property string firmwareUpdate: online && device ? stateData.ota === "available"
    ? (sha256(stateData.applicationSha256) && sha256(Protocol.omaSha256) && stateData.applicationSha256 !== Protocol.omaSha256 ? "available" : "unknown")
    : ["current", "usb", "unknown"].includes(stateData.ota) ? stateData.ota : "" : ""
  readonly property string otaTarget: firmwareUpdate === "available" && Protocol.id(device) && Protocol.privateIp(ip)
    ? [device, ip, stateData.applicationSha256, Protocol.omaSha256].join(":") : ""
  readonly property bool otaEligible: !!otaTarget && sessionLocked === false && !usbOwner && !updater.busy
    && updater.state !== "restart" && !wifiBusy && !suspended && power && !locked && !pairing && !stateData.setup && sha256(token)
  readonly property bool otaBusy: !!ota.operation
  readonly property bool otaUpdating: ota.operation === "ota"
  readonly property Item otaCodeOwner: otaExpiry.running ? ota.owner : null
  property string otaNotice: ""
  onOtaEligibleChanged: if (!otaEligible) invalidateOta()
  onOtaTargetChanged: if (ota.target !== otaTarget) invalidateOta()
  function invalidateOta() {
    if (!otaUpdating) cancelOta(ota.owner)
    else if (!ota.started) { otaNotice = "ota.cancelled"; ota.finish() }
  }
  readonly property string updateNotice: otaUpdating ? "ota.progress" : updatingPlugin ? "plugin.updating"
    : updater.state === "restart" ? "plugin.restartTitle" : updater.available && ["available", "usb"].includes(firmwareUpdate)
    ? "updates.available" : updater.available ? "plugin.available"
    : firmwareUpdate === "available" ? "ota.available" : firmwareUpdate === "usb" ? "ota.usbTitle" : ""

  function requestOta(owner) {
    if (!owner || !otaEligible || otaBusy || ota.owner) return
    // A previous cancellation must not arrive after a new code is issued.
    queue = queue.filter(action => action.op !== "otaCancel")
    otaNotice = ""
    ota.owner = owner
    ota.target = otaTarget
    ota.operation = "ota-code"
    pump()
  }
  function cancelOta(owner) {
    if (!owner || ota.owner !== owner || otaUpdating) return
    const clear = otaExpiry.running && online && ota.target === otaTarget
    otaExpiry.stop()
    ota.owner = null
    if (clear) control({op: "otaCancel"})
  }
  function confirmOta(owner, code) {
    if (!owner || otaCodeOwner !== owner || otaBusy || !otaEligible || ota.target !== otaTarget
        || Date.now() >= ota.expires || !validOtaCode(code)) return
    ota.code = normalizeOtaCode(code)
    ota.operation = "ota"
    otaExpiry.stop()
    ota.owner = null
    pump()
  }
  function dispatchOta() {
    if (!otaBusy || ota.started || transmitting) return
    if (!otaEligible || ota.target !== otaTarget || (otaUpdating ? Date.now() >= ota.expires : !ota.owner)) {
      if (otaUpdating) otaNotice = "ota.cancelled"
      ota.finish()
      return
    }
    ota.started = true
    if (otaUpdating) suspend()
    else ota.expires = Date.now() + 180000
    ota.command = ["/usr/bin/bash", script, ota.operation].concat(ota.target.split(":"), otaUpdating ? ["--confirm-ota"] : [])
    ota.session = token
    ota.stdinEnabled = true
    ota.running = true
  }
  Timer {
    id: otaExpiry
    onTriggered: {
      root.otaNotice = "ota.expired"
      root.cancelOta(ota.owner)
    }
  }
  Process {
    id: ota
    property Item owner: null
    property string target: ""
    property string operation: ""
    property string code: ""
    property string session: ""
    property var result: null
    property bool started: false
    property double expires: 0
    onStarted: {
      // A revoked or replaced desktop session must not supply a new token to this target.
      if (session === root.token && (root.otaUpdating || owner))
        write(session + "\n" + (code ? code + "\n" : ""))
      session = code = ""
      stdinEnabled = false
    }
    stdout: SplitParser {
      onRead: function(line) {
        if (!line) return
        try { ota.result = line.length <= 2048 ? JSON.parse(line) : null }
        catch (_) { ota.result = null }
      }
    }
    function finish(keepOwner = false) {
      if (!keepOwner) owner = null
      code = ""
      result = null
      started = false
      operation = ""
      Qt.callLater(root.pump)
    }
    onExited: function(exitCode, status) {
      const args = target.split(":"), updating = root.otaUpdating, e = result
      const ok = !exitCode && !status && e?.event === "complete" && e.operation === operation && e.device === args[0]
      const error = e?.event === "error" ? e.code : ""
      if (updating) {
        root.otaNotice = ok && e.applicationSha256 === args[3] ? "ota.done"
          : error === "ota_recovery" ? "ota.recovery" : error === "ota_failed" ? "ota.failed" : "ota.unconfirmed"
        root.stateData = Object.assign({}, root.stateData, {ota: undefined, applicationSha256: undefined})
        finish()
        root.resume()
      } else if (owner && root.otaEligible && target === root.otaTarget) {
        const remaining = expires - Date.now()
        if (ok && remaining > 0) {
          otaExpiry.interval = remaining
          otaExpiry.restart()
          finish(true)
        } else {
          root.otaNotice = error === "ota_recovery" ? "ota.recovery" : ok ? "ota.expired" : "ota.codeFailed"
          finish()
        }
      } else {
        // Closing the panel while requesting the code can race its reply.
        // Clear it on the same display before accepting another request.
        const clear = ok && root.online && target === root.otaTarget
        finish()
        if (clear) root.control({op: "otaCancel"})
      }
    }
  }

  // Verification and programming interrupt Wi-Fi. Don't confuse that
  // temporary loss with a revoked credential.
  function suspend() {
    if (!device || suspended) return
    suspended = true
    online = false
    queue = []
    queued = -1
    level = confirmed
  }
  function resume() {
    if (!suspended || (otaUpdating && ota.started)) return
    suspended = false
    refresh()
  }
  property int level: 20
  property int confirmed: 20
  property int queued: -1
  property double syncedAt: 0
  property string theme: ""
  onThemeChanged: if (device) themeDelay.restart()
  property var stateData: ({})
  readonly property int workspace: stateData.workspace ?? 1
  readonly property int viewIndex: stateData.viewIndex ?? 1
  readonly property int viewCount: stateData.viewCount ?? 1
  readonly property int mode: stateData.mode ?? -1
  readonly property bool hasModes: Protocol.supportsModes(stateData.firmware) && mode >= 0 && viewToken > 0 && !!stateData.workspaceSeconds
  readonly property int viewToken: stateData.viewToken ?? 0
  readonly property var selection: ({target: workspace, page: viewIndex, count: viewCount, viewToken})
  readonly property bool hasViewPrefs: !!(stateData.layouts && stateData.intervals && stateData.visible)
  readonly property bool webPreview: stateData.preview ?? false
  readonly property bool canSetPreview: online && phone && !pairing && !stateData.setup && stateData.preview !== undefined
  readonly property int webRequest: online && !pairing && !stateData.setup ? stateData.webRequest ?? 0 : 0
  readonly property bool webSession: online && stateData.webSession === true
  readonly property bool sessionPreview: webSession && stateData.sessionPreview === true
  readonly property bool canSetSessionPreview: webSession && !pairing && !stateData.setup && stateData.sessionPreview !== undefined
  readonly property int available: stateData.available ?? 1
  readonly property int rotationSeconds: stateData.rotation ?? 0
  readonly property int workspaceSeconds: stateData.workspaceSeconds ?? lastRotation
  readonly property bool power: stateData.power ?? true
  readonly property bool supportsLock: typeof stateData.lockFollow === "boolean"
  readonly property bool lockFollow: stateData.lockFollow ?? true
  readonly property bool locked: stateData.locked === true
  // Only the bar API supplies the lock state to third-party widgets.
  // Wait for it before sharing and deduplicate transitions across monitors.
  property var sessionLocked
  function setSessionLocked(value) {
    if (typeof value !== "boolean" || value === sessionLocked) return
    const wasPaused = feedsPaused
    sessionLocked = value
    syncLock()
    if (online && wasPaused && !feedsPaused) shared.forEach(s => enqueue(s))
  }
  readonly property bool feedsPaused: lockFollow && sessionLocked !== false
  // Only ordinary LAN work belongs to this service. A detached flash
  // operation owns its own maintenance lock and survives plugin unload.
  Component.onDestruction: cancelRequest()
  function cancelRequest() {
    if (!send.active || send.cancelled) return
    send.cancelled = true
    if (send.running && send.processId > 0) send.signal(15)
  }
  function cancelFeed() {
    // Keep the queue serialized until exit; cancellation isn't a LAN failure.
    if (sources.includes(send.action)) cancelRequest()
  }
  function syncLock() {
    if (feedsPaused) {
      queue = queue.filter(a => !sources.includes(a))
      cancelFeed()
    }
    if (!online || !supportsLock || !lockFollow || sessionLocked === undefined) return
    // Put the latest transition ahead of telemetry and throttled sliders.
    if (queue[0]?.op === "lock") queue.shift()
    queue.unshift({op: "lock", locked: sessionLocked})
    pump()
  }
  readonly property bool follow: stateData.follow ?? true
  readonly property int clock: stateData.clock ?? 0
  readonly property int fontOverride: stateData.fontOverride ?? -1
  readonly property bool phone: stateData.phone ?? false
  readonly property int pairing: stateData.pairing ?? 0
  readonly property bool desktopInvitation: pairing > 0 && stateData.pairDesktop === true
  property string browserCode: ""
  property bool invalidWeatherCity: false
  property int weatherMinutes: 15
  property string weatherUnit: ""
  function weatherSettings(settings) {
    const minutes = Math.min(35791, Math.max(1, parseInt(settings.refreshMinutes, 10) || 15))
    const unit = settings.unit || ""
    if (weatherMinutes === minutes && weatherUnit === unit) return
    weatherMinutes = minutes
    weatherUnit = unit
    if (online && shared.includes("weather")) weatherChange.restart()
  }
  property var frames: ({})
  property int lastRotation: 10
  // Only keep the acknowledged, opt-in payloads in memory. The renderer
  // never reads providers or receives the desktop credential.
  function frame(source, value) {
    const next = Object.assign({}, frames)
    if (value && shared.includes(source)) next[source] = {value, time: Date.now()}
    else delete next[source]
    frames = next
  }
  onOnlineChanged: if (!online) {
    // A disconnected queue is dropped, including a save waiting behind a refresh.
    if (savingViews) notice = "error.settings_save_failed"
    viewDelay.stop()
    viewEdits = {}
    frames = {}
    browserCode = ""
  }
  Timer {
    id: codeExpiry
    onTriggered: root.browserCode = ""
  }
  // Omarchy writes here when a city is chosen or cleared. Watch only
  // with consent; the helper validates the coordinates, not the panel.
  FileView {
    path: root.shared.includes("weather") ? Quickshell.env("HOME") + "/.local/state/omarchy/settings/weather.json" : ""
    watchChanges: true
    printErrors: false
    onFileChanged: weatherChange.restart()
  }
  Timer {
    id: weatherChange
    interval: 450
    onTriggered: if (root.online && root.shared.includes("weather")) root.enqueue("weather")
  }
  property string notice: ""
  property var queue: []
  readonly property var sources: ["agents", "system", "weather"]
  property var shared: []
  property var pendingClear: []
  property var unavailable: []
  property bool stateError: false

  Remembered {
    id: store
    script: root.script
    onRestored: e => { if (!root.device) root.start(e) }
  }
  FileView {
    id: consent
    path: store.stateReady ? root.stateHome + "/omavibetv/sharing.json" : ""
    property bool readFailed: false
    onLoaded: readFailed = false
    onLoadFailed: error => readFailed = error !== FileViewError.FileNotFound
    function records() {
      const raw = text()
      if (!path || readFailed) throw Error("Cannot read sharing settings")
      const data = JSON.parse(raw || "{}")
      if (!data || typeof data !== "object" || Array.isArray(data)) throw Error("Invalid sharing settings")
      return data
    }
    function update(id, sources) {
      try {
        const data = records()
        if (sources.length) data[id] = {device: id, shared: sources,
          agentPanel: sources.includes("agents"), autoLocation: sources.includes("weather")}
        else if (data[id]) delete data[id]
        else return
        root.stateError = false
        setText(JSON.stringify(data))
      } catch (_) { root.stateError = true }
    }
    blockLoading: true
    blockWrites: true
    atomicWrites: true
    printErrors: false
    onSaveFailed: { root.stateError = true; reload() }
  }
  function stop() {
    cancelOta(ota.owner)
    if (!otaUpdating) otaNotice = ""
    wifiPaused = false
    wifiRequest = null
    device = ""
    token = ""
    if (!otaUpdating) suspended = false
    ip = ""
    online = false
    syncedAt = 0
    queued = -1
    queue = []
    shared = []
    pendingClear = []
    unavailable = []
    invalidWeatherCity = false
    frames = {}
    browserCode = ""
    codeExpiry.stop()
    stateError = false
    stateData = {}
    lastRotation = 10
    notice = ""
    afterRestart.stop()
    themeDelay.stop()
    throttle.stop()
  }
  function disassociate(id) {
    if (!Protocol.id(id)) return
    if (device === id) stop()
    if (store.device === id) store.forget()
    consent.update(id, [])
  }
  function start(e) {
    stop()
    device = e.device
    ip = e.ip
    token = e.token
    level = confirmed = e.brightness
    try {
      const saved = consent.records()[device]
      if (saved?.device === device && Array.isArray(saved.shared))
        // Older opt-ins covered only limited quotas or saved-city weather.
        shared = sources.filter(s => saved.shared.includes(s)
          && (s !== "agents" || saved.agentPanel === true)
          && (s !== "weather" || saved.autoLocation === true))
    } catch (_) { stateError = true } // No sharing without an explicit per-device opt-in.
    refresh()
  }
  function share(source, enabled) {
    if (!device || !sources.includes(source) || enabled === shared.includes(source) || (enabled && !online)) return
    shared = enabled ? shared.concat(source) : shared.filter(s => s !== source)
    if (!enabled && send.action === source) cancelFeed()
    consent.update(device, shared)
    unavailable = unavailable.filter(s => s !== source)
    if (!enabled) frame(source, null)
    if (source === "weather") invalidWeatherCity = false
    // Replace unsent requests, including a queued clear if re-enabled.
    queue = queue.filter(a => a !== source && a.op !== source)
    pendingClear = enabled ? pendingClear.filter(s => s !== source) : pendingClear.concat(source)
    if (!online) return
    if (enabled) return enqueue(source)
    // Clear before any further collection, but never delay a lock.
    queue.splice(queue[0]?.op === "lock" ? 1 : 0, 0, {op: source, clear: true})
    pump()
  }
  function refresh() { enqueue("profile") }
  function reconnect(address) {
    if (!device || online || suspended || transmitting || !Protocol.privateIp(address)) return
    // Probe with the existing ID and credential. Only accept() changes the session address.
    notice = ""
    enqueue({op: "reconnect", address})
  }
  function adjust(value) {
    if (!online || !Protocol.brightness(value)) return
    level = queued = value
    if (!throttle.running) throttle.start()
    enqueue("brightness")
  }
  // Recheck at dispatch: a status ahead of this click can expire the
  // request or end the session. Never fall back to the paired browser.
  function validAction(action) {
    if (sources.includes(action)) return !feedsPaused && shared.includes(action)
    if (action.op === "reconnect") return !online && Protocol.privateIp(action.address)
    if (action.op === "view" && action.page !== undefined) {
      if (locked || pairing || !hasModes) return false
      // Rotation may have moved on. Only the TV can check a different
      // workspace's token, but reject known stale menus before dispatch.
      if (!action.viewToken || !(available & (1 << (action.target - 1))) || (action.target === workspace
          && (action.viewToken !== viewToken || action.page > viewCount))) {
        notice = "settingRejected"
        return false
      }
    }
    if (action.op === "lock") return supportsLock && lockFollow
    if (action.lockFollow !== undefined) return supportsLock
    if (action.op === "webSession") return webRequest > 0 && action.request === webRequest && typeof action.allow === "boolean"
    if (action.op === "webPreview") return action.client === "session" ? canSetSessionPreview : action.client === undefined && canSetPreview
    if (action.op === "revoke" && action.client === "session") return webSession
    return true
  }
  function control(action) {
    if (!online || !validAction(action) || (action.workspace && !(available & (1 << (action.workspace - 1))))) return
    notice = ""
    enqueue(action)
  }
  function resumeInterval(target) {
    return stateData.resumeIntervals?.[target - 1] ?? [10, 10, 10, 15][target - 1]
  }
  // Keep only changed fields, keyed by the editor's target (not the rotating
  // workspace). The shared queue outlives the popup and serializes flash writes.
  property var viewEdits: ({})
  readonly property var writingViews: online && send.active && send.action.op === "viewPrefs" ? send.action : null
  readonly property bool savingViews: !!writingViews || Object.keys(viewEdits).length > 0
  Timer { id: viewDelay; interval: 300; onTriggered: root.enqueue("views") }
  function viewBase(target) {
    if (writingViews?.target === target) return writingViews
    const i = target - 1
    return {op: "viewPrefs", target, layout: stateData.layouts?.[i] ?? 0,
            interval: stateData.intervals?.[i] ?? 0, visible: stateData.visible?.[i] ?? 1}
  }
  function editView(target, key, value) {
    if (!online || pairing || !hasViewPrefs || (key === "visible" && !value)) return
    const base = viewBase(target)
    const changes = Object.assign({}, viewEdits[target])
    if ((changes[key] ?? base[key]) === value) return
    if (base[key] === value) delete changes[key]
    else changes[key] = value
    const edits = Object.assign({}, viewEdits)
    if (Object.keys(changes).length) edits[target] = changes
    else delete edits[target]
    viewEdits = edits
    notice = ""
    if (!Object.keys(edits).length) viewDelay.stop()
    else viewDelay.restart()
  }
  function nextViewWrite() {
    const edits = Object.assign({}, viewEdits)
    for (const key of Object.keys(edits)) {
      const base = viewBase(Number(key))
      const changes = edits[key]
      delete edits[key]
      if (!Object.keys(changes).some(k => base[k] !== changes[k])) continue
      if (pairing || !hasViewPrefs) {
        notice = "error.settings_save_failed"
        break
      }
      viewEdits = edits
      return Object.assign(base, changes)
    }
    viewEdits = {}
    return null
  }
  function chooseView(frame, page, nextMode, seconds) {
    if (!frame || !Number.isInteger(page) || page < 1 || page > frame.count) return
    const action = {op: "view", target: frame.target, page, viewToken: frame.viewToken}
    if (nextMode !== undefined) action.mode = nextMode
    if (nextMode && seconds !== undefined) action.seconds = seconds
    control(action)
  }
  function setMode(nextMode, frame = selection, seconds) {
    chooseView(frame, frame.page, nextMode, seconds)
  }
  function toggleRotation(frame = selection) {
    if (locked || pairing) return
    if (hasModes) setMode(mode === 2 ? 0 : 2, frame)
    else control({op: "view", rotation: rotationSeconds ? 0 : lastRotation})
  }
  function togglePower() { control({op: "view", power: !power}) }
  function step(direction) {
    if (!locked && available !== 1) control({op: "view", step: direction})
  }

  // FIFO with one pending slot per recurring request. Slider drags and
  // wheel bursts must not starve status, data refreshes or other controls.
  function enqueue(action) {
    if (!device || suspended || queue.includes(action) || (sources.includes(action) && !shared.includes(action))) return
    if ((action.step || action.viewStep) && queue.filter(a => a.step || a.viewStep).length >= 3) return
    queue.push(action)
    pump()
  }
  function pump(status = false) {
    if (status) return enqueue("status")
    if (otaBusy) return dispatchOta()
    if (!device || suspended || send.active) return
    if (wifiRequest) {
      if (wifiReady && wifiRequest.ssidHex === stateData.ssidHex)
        queue.unshift({op: wifiRequest.op, confirmed: true})
      wifiRequest = null
    }
    if (!queue.length) return
    if (!validAction(queue[0])) {
      queue.shift()
      return pump()
    }
    if (queue[0] === "brightness" && throttle.running) return
    const queuedAction = queue.shift()
    send.action = queuedAction === "views" ? (viewDelay.running ? null : nextViewWrite()) : queuedAction
    if (!send.action) return pump()
    send.cancelled = false
    send.active = true
    send.session = token
    send.result = null
    send.sent = send.action === "brightness" ? queued : -1
    if (send.sent >= 0) queued = -1
    const reconnecting = send.action.op === "reconnect"
    const arg = reconnecting ? "status" : send.action === "weather" ? "weather-auto"
      : send.sent >= 0 ? String(send.sent) : typeof send.action === "string" ? send.action : JSON.stringify(send.action)
    send.command = ["/usr/bin/bash", script, "lan", device, reconnecting ? send.action.address : ip, arg]
    send.stdinEnabled = true
    send.running = true
  }
  function accept(e, action) {
    const connected = !online
    wifiPaused = false
    online = true
    ip = e.ip
    confirmed = e.brightness
    if (action === "profile") syncedAt = Date.now()
    // Retain optional fields across partial acknowledgements, not raw events.
    const next = Object.assign({}, stateData)
    for (const key of ["workspace", "agentPage", "available", "rotation", "power", "follow", "clock", "fontOverride", "phone", "pairing",
                       "pairDesktop", "colors", "clockSet", "hour12", "signal", "font", "setup", "preview",
                       "layouts", "intervals", "visible", "viewIndex", "viewCount", "firmware"])
      if (e[key] !== undefined) next[key] = e[key]
    // A full status must retire old approvals and unsupported capabilities.
    const full = action === "status" || action === "profile" || action.op === "reconnect"
    const wasFollowing = supportsLock && lockFollow
    const wasPaused = feedsPaused
    for (const key of ["webRequest", "webSession", "sessionPreview", "lockFollow", "locked", "resumeIntervals", "saveFailed",
                       "mode", "workspaceSeconds", "viewToken", "ota", "applicationSha256", "ssidHex"])
      if (full || e[key] !== undefined) next[key] = e[key]
    if (e.firmware !== undefined && !Protocol.supportsLock(e.firmware)) next.lockFollow = undefined
    stateData = next
    if (webRequest && notice === "requestExpired") notice = ""
    if (!pairing || desktopInvitation) browserCode = ""
    if (action.op === "allow" && action.client === "phone" && pairing && !desktopInvitation
        && Number.isInteger(e.browserCode) && /^[1-9][0-9]{5}$/.test(String(e.browserCode))) {
      browserCode = String(e.browserCode)
      codeExpiry.interval = Math.min(pairing, 120) * 1000
      codeExpiry.restart()
    }
    if (sources.includes(action) && shared.includes(action)) {
      frame(action, e.frame)
      if (action === "weather") invalidWeatherCity = false
    }
    for (let i = 0; i < sources.length; i++) {
      const current = frames[sources[i]]
      if (!current || (available & (2 << i))) continue
      // Filtering Agents down to Details can hide its workspace while
      // fresh quota cards still belong on Overview.
      if (sources[i] === "agents" && next.visible?.[1] === 2 && Date.now() - current.time < 90000) continue
      frame(sources[i], null)
    }
    if (rotationSeconds) lastRotation = rotationSeconds
    if (action.op === "viewPrefs") {
      const i = action.target - 1
      if (e.layouts?.[i] !== action.layout || e.intervals?.[i] !== action.interval || e.visible?.[i] !== action.visible)
        notice = "error.settings_save_failed"
    }
    if (action.op === "restart") {
      online = false
      queue = []
      queued = -1
      afterRestart.restart()
      return
    }
    if (action.op === "revoke" && action.client === "desktop") {
      disassociate(device)
      return
    }
    if (e.desktop === false) { revoked(); return }
    if (connected || !wasFollowing || (e.locked !== undefined && locked !== sessionLocked)) syncLock()
    if (!connected && wasPaused && !feedsPaused) shared.forEach(s => enqueue(s))
    if (sources.includes(action)) unavailable = unavailable.filter(s => s !== action)
    if (action.clear) pendingClear = pendingClear.filter(s => s !== action.op)
    // A shell restart loses pendingClear, but the TV can still have the old feed.
    // Check fresh availability, not cached state, and respect toggles during the request.
    if (connected || full) sources.forEach((s, i) => {
      // Hidden quota cards can still contribute to Overview.
      const present = (e.available & (2 << i)) || (s === "agents" && e.agentPages > 0)
      if (shared.includes(s) || (!pendingClear.includes(s) && !present)) return
      if (!queue.some(a => a.op === s && a.clear)) enqueue({op: s, clear: true})
    })
    if (connected) {
      if (notice === "error.wifi_firmware_required" || notice === "error.lan_failed") notice = ""
      if (action.op === "reconnect") refresh()
      shared.forEach(s => enqueue(s))
    }
  }
  function revoked() {
    disassociate(device)
    notice = "accessRevoked"
  }
  function failed(e, action) {
    const code = Protocol.errorCode(e)
    if (action.op === "viewPrefs") notice = "error.settings_save_failed"
    if (code === "access_revoked") {
      revoked()
    } else if (action.op === "reconnect") {
      notice = code === "wifi_firmware_required" ? "error.wifi_firmware_required" : "error.lan_failed"
    } else if ((action.op === "webSession" || action.client === "session") && ["command_rejected", "pairing_failed"].includes(code)) {
      if (action.op === "webSession") stateData = Object.assign({}, stateData, {webRequest: 0})
      notice = action.op === "webSession" ? "requestExpired" : "settingRejected"
      enqueue("status")
    } else if (code === "pairing_busy") {
      notice = "error.pairing_busy"
      enqueue("status")
    } else if ((code === "data_unavailable" || code === "weather_location") && sources.includes(action)) {
      frame(action, null)
      if (action === "weather") invalidWeatherCity = code === "weather_location" && shared.includes(action)
      if (shared.includes(action) && !unavailable.includes(action)) unavailable = unavailable.concat(action)
    } else if (code === "settings_save_failed") {
      notice = "error.settings_save_failed"
    } else if (["command_rejected", "pairing_failed", "invalid_profile", "sync_unconfirmed", "data_unavailable"].includes(code)) {
      if (action.op !== "viewPrefs") notice = "settingRejected"
      if (action.op === "view" || (action === "profile" && !online)) enqueue("status")
    } else {
      if (code === "wifi_firmware_required") notice = "error.wifi_firmware_required"
      online = false
      queued = -1
      queue = []
    }
  }
  Timer { id: afterRestart; interval: 5000; onTriggered: root.refresh() }
  Timer { id: throttle; interval: 100; onTriggered: root.pump() }
  Timer { id: themeDelay; interval: 350; onTriggered: root.refresh() }
  Timer {
    running: !!root.device && !root.suspended
    repeat: true
    interval: root.online ? 900000 : 30000
    onTriggered: root.refresh()
  }
  // Refresh the host indicator even without sharing or a visible panel.
  Timer {
    running: root.online
    interval: root.pairing ? 3000 : 30000
    repeat: true
    onTriggered: root.pump(true)
  }
  component Feed: Timer {
    required property string source
    running: root.online && !root.feedsPaused && root.shared.includes(source)
    repeat: true
    onTriggered: root.enqueue(source)
  }
  Feed { source: "agents"; interval: 45000 }
  Feed { source: "system"; interval: 15000 }
  Feed { source: "weather"; interval: (root.unavailable.includes("weather") ? 1 : root.weatherMinutes) * 60000 }
  Timer {
    // A real timeout, unlike an opt-out, is a connection failure.
    running: send.running
    interval: send.action === "profile" ? 18000 : 16000
    onTriggered: send.signal(15)
  }
  Process {
    id: send
    environment: ({OMAVIBETV_URGENT: Commons.Color.bar.active.toString()})
    property bool active: false
    property bool cancelled: false
    property string session: ""
    property int sent: -1
    property var action: ""
    property var result: null
    onStarted: {
      if (cancelled) signal(15)
      else write(session + "\n")
      stdinEnabled = false
    }
    stdout: SplitParser {
      onRead: function(line) {
        if (!line) return
        try { send.result = line.length <= 16384 ? JSON.parse(line) : null }
        catch (_) { send.result = null }
      }
    }
    onExited: function(code, status) {
      // Let a confirmed revocation finish before a queued USB operation.
      if (!cancelled && root.device && session === root.token && (!root.suspended || action.op === "revoke")) {
        if (root.isWifiAction(action)) root.wifiResult(result, action, !code && !status)
        else if (!code && !status && Protocol.network(result, root.device) && (sent < 0 || sent === result.brightness))
          root.accept(result, action)
        else root.failed(result, action)
        if (root.suspended) root.online = false
        if (root.queued < 0) root.level = root.confirmed
      }
      session = ""
      result = null
      active = false
      Qt.callLater(() => {
        if (root.online && !viewDelay.running && root.savingViews) root.enqueue("views")
        root.pump()
      })
    }
  }
}
