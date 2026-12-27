import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons as Commons
import "Protocol.js" as Protocol

Item {
  id: root
  required property Service live
  required property bool opened
  readonly property string script: live.script
  property string page: "search"
  property var ports: []
  property var usbAccess: ({})
  readonly property string lockedNode: usbAccess[port] || ""
  // Polkit can take focus and close the popup. Keep a failure for the same
  // adapter on reopen, never for a replacement at the same path.
  property var accessError: null
  readonly property string accessFailure: accessError?.port === port && accessError.inode === lockedNode ? accessError.code : ""
  function clearConsent() {
    if (prompt === "usbAccess") prompt = ""
  }
  onPortChanged: clearConsent()
  onLockedNodeChanged: clearConsent()
  property var pending: []
  property var recoverable: []
  // A saved installation is a destination, never a claim about a USB adapter.
  property string savedId: ""
  property int brightness: 20
  property var lastSync: null
  readonly property bool dashboard: page === "dashboard"
  readonly property bool syncBusy: ["sync", "wifi", "pair", "challenge", "forget-wifi", "wifi-on", "authorize"].includes(operation)
  property string prompt: ""
  readonly property bool hardwareBlocked: live.usbBlocked || (!!live.usbOwner && live.usbOwner !== root)
  readonly property bool otaCodeReady: live.otaCodeOwner === root
  readonly property bool canRequestOta: opened && online && live.otaEligible && !live.otaBusy && !live.otaCodeOwner
  function checkPlugin() { if (opened) live.pluginUpdates.check() }
  function updatePlugin() {
    if (opened && prompt === "pluginUpdate") live.pluginUpdates.update()
  }
  function requestOta() { if (canRequestOta) live.requestOta(root) }
  function cancelOta() { live.cancelOta(root) }
  function confirmOta(code) {
    if (opened && prompt === "otaUpdate" && otaCodeReady) live.confirmOta(root, code)
  }
  onOtaCodeReadyChanged: if (!otaCodeReady && prompt === "otaUpdate") prompt = ""
  Component.onDestruction: {
    if (!live) return
    live.cancelOta(root)
    if (live.usbOwner === root) live.usbOwner = null
  }
  property string foundId: ""
  property string foundIp: ""
  property bool updateRequired: false
  property bool pairingBlocked: false
  property int seconds: 0
  Timer {
    running: root.opened && root.prompt === "pair" && root.seconds > 0
    interval: 1000
    repeat: true
    onTriggered: root.seconds--
  }
  onPairedChanged: prompt = ""
  Connections {
    target: root.live
    function onNoticeChanged() {
      if (root.live.notice === "accessRevoked") root.discover()
      if (root.live.notice === "networkForgotten") {
        root.wifiSaved = root.synced = false
        root.foundId = root.foundIp = ""
      }
    }
    function onTransmittingChanged() {
      if (!root.live.transmitting && root.waitingForLan) {
        root.waitingForLan = false
        proc.running = true
      }
    }
  }
  Connections {
    target: root.live.pluginUpdates
    function onBlockedChanged() { if (target.blocked && root.prompt === "pluginUpdate") root.prompt = "" }
    function onAvailableChanged() { if (!target.available && root.prompt === "pluginUpdate") root.prompt = "" }
  }
  property bool waitingForLan: false
  onPageChanged: prompt = ""
  readonly property bool paired: !!savedId && root.live.device === savedId
  readonly property bool online: paired && root.live.online
  readonly property int level: paired ? root.live.level : brightness
  readonly property bool upgrade: custom && Protocol.upgradeable(firmware)
  readonly property bool keepSettings: reinstall || (upgrade && Protocol.keepsSettings(firmware))
  readonly property bool needsUpgrade: !stock && !paired && (updateRequired ||
    (!foundId && Protocol.upgradeable(firmware || lastSync?.firmware)))
  readonly property bool reinstall: custom && firmware === Protocol.omaVersion
  readonly property bool installSource: custom || stock
  property bool sharing: false
  property string theme: ""
  onThemeChanged: root.live.theme = theme
  function adjust(value) {
    if (online) root.live.adjust(value)
    else if (!paired && !syncBusy) brightness = value
  }
  property bool wifiSaved: false
  readonly property bool verifiedUsb: reinstall
    && device === savedId && !!port && ports.includes(port)
  readonly property bool canPair: opened && (dashboard || (!savedId && ["empty", "device"].includes(page)))
    && !busy && !hardwareBlocked && !root.live.device && !sharing && !pending.length && !root.live.storage.operation
  readonly property bool connectable: canPair && !!foundId && !pairingBlocked && !needsUpgrade
  Timer {
    running: root.canPair && !root.prompt
    interval: 12000
    repeat: true
    onTriggered: root.discover()
  }
  // Public identity only. Discovery never requests a code, opens USB, or sends a token.
  function discover() {
    if (!canPair || discovery.running || prompt) return
    discovery.target = savedId
    discovery.result = null
    discovery.command = ["/usr/bin/bash", script, "discover", savedId || "auto", "auto"]
    discovery.running = true
  }
  Process {
    id: discovery
    property string target: ""
    property var result: null
    stdout: SplitParser {
      onRead: function(line) {
        try { discovery.result = JSON.parse(line) } catch (_) { discovery.result = null }
      }
    }
    onExited: function(code, status) {
      const e = result
      if (!root.canPair || root.prompt || target !== root.savedId) return
      if (code || status || e?.event !== "complete" || !Protocol.id(e.device) ||
          (target && e.device !== target) || !Protocol.privateIp(e.ip)) {
        root.foundId = root.foundIp = ""
        root.pairingBlocked = root.updateRequired = false
        return
      }
      root.updateRequired = e.supported !== true
      root.pairingBlocked = !root.updateRequired && e.challenge !== true
      if (!root.pairingBlocked && root.failure === "pairing_busy") root.failure = ""
      root.foundId = e.device
      root.foundIp = e.ip
    }
  }
  function connectDisplay(address = "") {
    if (!canPair || operation || (address && !Protocol.privateIp(address)) ||
        (!address && !connectable && prompt !== "address" && prompt !== "pair")) return
    failure = ""
    run(["challenge", savedId || (address ? "auto" : foundId) || "auto", address || foundIp || "auto"])
  }
  Connections {
    target: root.live.storage
    function onRestored(session) {
      if (root.opened && !root.operation && !root.pending.length && ["empty", "device", "dashboard"].includes(root.page)) {
        root.selectDisplay(session.device)
        root.page = "dashboard"
      }
    }
  }
  function pairCode(code, remember = false) {
    if (!canPair || operation || prompt !== "pair" || !seconds || !/^\d{6}$/.test(code)
        || !Protocol.id(foundId) || !Protocol.privateIp(foundIp)) return
    failure = ""
    proc.remember = remember
    run(["pair", foundId, foundIp], code)
  }
  function authorize() {
    if (!opened || operation || hardwareBlocked || prompt !== "usbAccess" || !lockedNode || !ports.includes(port)
        || !(page === "device" || (dashboard && !paired))) return
    prompt = ""
    accessError = null
    run(["authorize", port, lockedNode, "--confirm-access"])
  }
  readonly property bool canWakeWifi: opened && dashboard && paired && !online && !hardwareBlocked
    && !live.suspended && live.sessionLocked === false && !lockedNode && ports.includes(port) && !pending.length
  readonly property string wifiTarget: !opened || !dashboard || !paired ? ""
    : online && live.wifiReady && !live.wifiBusy ? savedId + ":" + live.stateData.ssidHex
    : canWakeWifi ? savedId + ":" + port : ""
  onWifiTargetChanged: if (["wifiOn", "wifiOff", "forgetNetwork"].includes(prompt)) prompt = ""
  function confirmWifi() {
    const action = prompt
    prompt = ""
    if (!wifiTarget || (operation && operation !== "scan")) return
    failure = ""
    if (action === "wifiOn") {
      if (!canWakeWifi || operation) return
      live.suspend()
      run(["wifi-on", port, savedId, "--confirm-wifi-on"])
    } else if (online) live.changeWifi(action)
  }
  function forgetWifi() {
    if (!opened || operation || hardwareBlocked || lockedNode || !ports.includes(port) || !Protocol.id(savedId) || pending.length ||
        prompt !== "forgetWifi" || (!paired && !verifiedUsb) || root.live.storage.operation ||
        !["dashboard", "verified", "device"].includes(page)) return
    root.live.suspend()
    prompt = ""
    failure = ""
    run(["forget-wifi", port, savedId, "--confirm-forget"])
  }
  function pair(remember = false) {
    if (!canSync || !sharing || root.live.device || needsUpgrade || root.live.storage.operation) return
    sharing = false
    firmware = ""
    device = ""
    synced = false
    failure = ""
    freeHeap = 0
    proc.remember = remember
    run(["wifi", port, savedId, String(brightness), "--save-current-wifi"])
  }
  readonly property bool canSync: dashboard && opened && !operation && !hardwareBlocked && !lockedNode && ports.includes(port)
    && Protocol.id(savedId) && !pending.includes(savedId) && Protocol.brightness(brightness)
  property bool canInstall: false
  property string firmware: ""
  // A VibeTV version string can also be the name of a custom release.
  property string stockKey: ""
  readonly property bool stock: jobId ? page === "restored" : !!stockKey
  readonly property bool custom: !stock && Protocol.custom(firmware)
  property bool synced: false
  property int freeHeap: 0
  readonly property bool programming: page === "restoring" || page === "installing"
  readonly property bool reviewing: page === "review" || page === "reviewInstall"
  property string port: ""
  property string device: ""
  property bool writable: false
  property var recoveryKeys: []
  property var recoveryByDevice: ({})
  property string jobRecovery: ""
  readonly property string recoveryKey: jobId ? jobRecovery : stock ? stockKey
    : resume || custom ? recoveryByDevice[device] || "" : ""
  readonly property string recoveryVersion: Protocol.recoveryVersion(recoveryKey, device)
  readonly property bool recoveryReady: !!recoveryVersion && recoveryKeys.includes(recoveryKey)
  readonly property var markers: pending.concat(recoverable)
  readonly property var readyMarkers: markers.filter(id => recoveryKeys.includes(recoveryByDevice[id]))
  // Consent and in-memory checks belong to exactly one verified source and backup.
  readonly property string recoveryTarget: [port, device, firmware, stock, recoveryKey, resume].join(":")
  property string checkedTarget: ""
  readonly property bool targetMatches: checkedTarget === recoveryTarget
  onRecoveryTargetChanged: {
    checkedTarget = ""
    acknowledged = false
    if (prompt === "flash") prompt = ""
  }
  readonly property string recoveryFolder: (root.live.stateHome === Quickshell.env("HOME") + "/.local/state"
    ? "~/.local/state" : "$XDG_STATE_HOME") + "/omavibetv/recovery"
  property bool resume: false
  property bool acknowledged: false
  property string failure: ""
  property string jobId: ""
  property var step: null
  property bool retrying: false
  property string operation: ""
  property bool rescanAfterExit: false
  readonly property bool busy: operation !== "" && operation !== "scan"

  // Share the last successful sync across bars in this login only. Never use
  // this history to select hardware or authorize a maintenance operation.
  FileView {
    id: history
    blockLoading: true
    atomicWrites: true
    printErrors: false
    path: Protocol.id(root.savedId) && Quickshell.env("XDG_RUNTIME_DIR")
      ? Quickshell.env("XDG_RUNTIME_DIR") + "/omavibetv/sync-" + root.savedId + ".json" : ""
  }
  function selectDisplay(id) {
    wifiSaved = false
    foundId = ""
    foundIp = ""
    updateRequired = pairingBlocked = false
    prompt = ""
    sharing = false
    savedId = id
    lastSync = null
    brightness = 20
    failure = ""
    if (!history.path) return
    try {
      const data = JSON.parse(history.text())
      if (data.device === id && Protocol.custom(data.firmware)
          && Protocol.brightness(data.brightness) && Number.isSafeInteger(data.time)
          && data.time > 0 && data.time <= Date.now()) {
        lastSync = data
        brightness = data.brightness
      }
    } catch (_) {} // No successful sync yet.
  }
  function choose(id, adapter) {
    if (!dashboard || operation || (id !== savedId && !recoverable.includes(id))
        || (adapter && !ports.includes(adapter))) return
    port = adapter
    device = ""
    firmware = ""
    synced = false
    selectDisplay(id)
    discover()
  }
  function sync() {
    if (!canSync || paired) return
    sharing = false
    firmware = ""
    device = ""
    synced = false
    failure = ""
    retrying = false
    run(["sync", port, savedId, String(brightness)])
  }
  function maintain() {
    if (!dashboard || busy) return
    failure = ""
    sharing = false
    page = custom ? "verified" : ports.length ? "device" : "empty"
  }
  function back() {
    if (!savedId || busy || !["device", "empty", "verified", "ready"].includes(page)) return
    if (!custom) { device = ""; firmware = ""; stockKey = "" }
    page = "dashboard"
  }

  function run(args, secret = "") {
    if (operation || (args[0] !== "scan" && hardwareBlocked)) return
    if (["info", "sync", "wifi", "forget-wifi"].includes(args[0])) wifiSaved = false
    if (args[0] !== "scan") root.live.usbOwner = root
    operation = args[0]
    proc.target = recoveryTarget
    proc.secret = secret
    proc.stdinEnabled = !!secret
    proc.events = []
    proc.invalid = false
    proc.command = ["/usr/bin/bash", script].concat(args)
    // Never start a USB reset in the middle of an authenticated request.
    waitingForLan = root.live.suspended && root.live.transmitting && args[0] !== "scan"
    if (!waitingForLan) proc.running = true
  }
  function reset(keepLive = false) {
    acknowledged = false
    device = ""
    resume = false
    step = null
    failure = ""
    jobId = ""
    // A LAN session can draw immediately; never reuse USB verification.
    port = ""
    ports = []
    usbAccess = ({})
    recoveryKeys = []
    stockKey = ""
    recoveryByDevice = ({})
    checkedTarget = ""
    writable = canInstall = false
    retrying = false
    firmware = ""
    synced = false
    selectDisplay(keepLive ? root.live.device : "")
    page = keepLive ? "dashboard" : "search"
    run(["scan"])
  }
  function check() {
    if (operation || hardwareBlocked || lockedNode || page !== "device" || !ports.includes(port)) return
    device = ""
    resume = false
    retrying = false
    failure = ""
    page = "check"
    root.live.suspend()
    run(["info", port])
  }
  function prepare() {
    if (!opened || operation || hardwareBlocked || page !== "verified" || !writable || recoveryReady || !stock
        || !ports.includes(port) || !Protocol.id(device) || pending.includes(device)) return
    failure = ""
    page = "preparing"
    root.live.suspend()
    run(["prepare", port, device, "--confirm-prepare"])
  }
  function rehearse() {
    if (!opened || operation || hardwareBlocked || page !== "verified" || !recoveryReady || !installSource
        || !ports.includes(port) || !Protocol.id(device) || pending.includes(device)) return
    startRehearsal()
  }
  function startRehearsal() {
    failure = ""
    acknowledged = false
    checkedTarget = ""
    page = "rehearsing"
    run(["rehearse", recoveryKey])
  }
  function testInstall() {
    if (!opened || operation || hardwareBlocked || page !== "ready" || !targetMatches || !recoveryReady || !writable || !canInstall || !installSource
        || !ports.includes(port) || !Protocol.id(device) || pending.includes(device)) return
    acknowledged = false
    failure = ""
    page = "testing"
    run(["test-install", recoveryKey])
  }
  function review(marker) {
    if (!opened || operation || hardwareBlocked || lockedNode || !writable || !ports.includes(port)) return
    if (marker) {
      if (page !== "device" || !readyMarkers.includes(marker)) return
      device = marker
      resume = true
      startRehearsal()
      return
    }
    if (page !== "ready" || !targetMatches || !recoveryReady || !Protocol.id(device)) return
    acknowledged = false
    failure = ""
    page = "review"
  }
  function cancelReview() {
    acknowledged = false
    if (!resume) { page = "ready"; return }
    device = ""
    resume = false
    page = "device"
  }
  function confirm() {
    if (!opened || operation || hardwareBlocked || lockedNode || !reviewing || !acknowledged || !targetMatches || !recoveryReady || !writable
        || !ports.includes(port) || !Protocol.id(device)) return
    const install = page === "reviewInstall"
    if (install && (!canInstall || !installSource || resume || pending.includes(device))) return
    if (resume ? !readyMarkers.includes(device) : pending.includes(device)) return
    acknowledged = false
    page = install ? "installing" : "restoring"
    step = null
    root.live.suspend()
    const op = install ? (reinstall ? "reinstall" : upgrade ? "upgrade" : "install") : resume ? "resume-restore" : "restore"
    run([op, port, device, install ? "--confirm-" + op : "--confirm-erase", recoveryKey])
  }
  function dismiss() {
    if (operation || hardwareBlocked) return
    // A previous USB sync is not the installed version after an upgrade.
    if (jobId && ["installed", "restored", "failed"].includes(page)) {
      if (page !== "failed" && Protocol.id(device)) {
        selectDisplay(device)
        if (history.path) history.setText("{}")
      }
      run(["dismiss", jobId])
    }
    else reset()
  }
  function fail(code, stay = false) {
    acknowledged = false
    failure = code
    if (code.includes("package") || code === "unsafe_recovery_state") recoveryKeys = []
    if (!stay) page = "error"
  }
  function scanned(e) {
    if (!Protocol.scan(e)) return fail("invalid_response")
    // A package can be moved or replaced without a USB hotplug. Invalidate
    // the rehearsal and any open confirmation, but keep the verified display.
    // Preserve keyboard focus on recovery actions when a poll changes nothing.
    const keys = e.recoveryKeys || [], receipts = e.recoveryByDevice || ({})
    if (recoveryKeys.join() !== keys.join()) recoveryKeys = keys
    if (JSON.stringify(recoveryByDevice) !== JSON.stringify(receipts)) recoveryByDevice = receipts
    if (!recoveryReady || !targetMatches) {
      checkedTarget = ""
      if (reviewing) cancelReview()
      if (page === "ready") page = "verified"
    }
    const previousNode = lockedNode
    usbAccess = e.usbAccess || ({})
    if (accessError && usbAccess[accessError.port] !== accessError.inode) accessError = null
    // A replacement may reuse the same tty number. Discard verification and
    // any pending consent, but unlocking alone must not navigate away.
    const changed = (!!lockedNode && lockedNode !== previousNode) || ports.join() !== e.candidates.join() || pending.join() !== e.pending.join()
      || recoverable.join() !== e.recoverable.join() || canInstall !== e.usbInstall || writable !== e.usbRestore
    if (!changed && !jobId && page !== "search" && !programming) return
    ports = e.candidates
    pending = e.pending
    recoverable = e.recoverable
    canInstall = e.usbInstall
    stockKey = ""
    firmware = ""
    step = null
    writable = e.usbRestore
    port = ports.length === 1 ? ports[0] : ""
    acknowledged = false
    device = ""
    resume = false
    jobId = ""
    synced = false
    // Interrupted jobs have priority. Do not silently match an arbitrary
    // adapter to a receipt; sync verifies the selected ID again on hardware.
    const known = pending.length ? "" : root.live.device || (recoverable.includes(savedId) ? savedId : recoverable[0] || "")
    selectDisplay(known)
    page = known ? "dashboard" : ports.length ? "device" : "empty"
    if (paired && !root.live.suspended) root.live.refresh()
    else if (!pending.length) discover()
  }
  function finished(code, normal) {
    const op = operation, stay = syncBusy, events = proc.events, last = events[events.length - 1]
    operation = ""
    proc.events = []
    proc.secret = ""
    const success = normal && code === 0 && !proc.invalid
    if (op === "wifi-on") {
      if (success && last?.event === "complete" && last.device === savedId && last.wifiSaved === true &&
          Protocol.privateIp(last.ip) && live.device === savedId) {
        live.ip = last.ip
        live.wifiPaused = false
      } else {
        const error = success ? "invalid_response" : Protocol.errorCode(last)
        fail(error === "wifi_unavailable" ? "wifi_failed" : error, true)
      }
      live.resume()
    }
    if (op === "info" || op === "prepare" || (!success && ["forget-wifi", "install", "upgrade", "reinstall", "restore", "resume-restore"].includes(op)))
      root.live.resume()
    if (success && (op === "wifi" || op === "pair") && Protocol.session(last, savedId || last?.device)
        && (op === "pair" || (last.wifiSaved === true && last.brightness === brightness))) {
      if (!savedId) selectDisplay(last.device)
      page = "dashboard"
      foundIp = foundId = ""
      root.live.start(last)
      if (proc.remember) root.live.storage.remember(last.device, last.ip, last.token)
      if (op === "wifi") {
        device = savedId
        firmware = Protocol.omaVersion
        wifiSaved = true
      }
    }
    if (op === "forget-wifi" && success && last?.event === "complete" && last.device === savedId) {
      if (paired) brightness = root.live.confirmed
      root.live.disassociate(savedId)
      synced = false
      wifiSaved = false
      foundId = foundIp = ""
      page = "dashboard"
      prompt = "forgotten"
    }
    if (op === "authorize" && (!success || last?.event !== "complete" || last.operation !== op
        || last.port !== port || last.inode !== lockedNode)) {
      accessError = {port: port, inode: lockedNode, code: success ? "invalid_response" : Protocol.errorCode(last)}
    }
    if (rescanAfterExit) {
      rescanAfterExit = false
      if (opened) Qt.callLater(root.reset)
      return
    }
    if (op === "wifi-on") return
    if (op === "authorize") {
      // Refresh eligibility only. Never chain a reset, sync or flash to consent.
      if (opened) run(["scan"])
      return
    }
    if (!success) {
      const error = Protocol.errorCode(last)
      if (op === "challenge") {
        if (error === "wifi_firmware_required") updateRequired = true
        if (error === "pairing_busy") pairingBlocked = true
        if (error === "lan_failed") foundId = foundIp = ""
      }
      if (op === "pair" && error === "pairing_busy") { seconds = 0; pairingBlocked = true }
      return fail(error, stay)
    }
    if (op === "challenge") {
      if (!opened) return
      if (last?.event !== "complete" || !Protocol.id(last.device) || (savedId && last.device !== savedId)
          || !Protocol.privateIp(last.ip) || !Number.isInteger(last.pairing) ||
          last.pairing <= 0 || last.pairing > 120) return fail("pairing_failed", true)
      foundId = last.device
      foundIp = last.ip
      updateRequired = pairingBlocked = false
      seconds = last.pairing
      prompt = "pair"
      return
    }
    if (op === "wifi" || op === "pair") {
      if (!paired) fail(op === "pair" ? "pairing_failed" : "wifi_failed", true)
      return
    }
    if (op === "forget-wifi") {
      if (prompt !== "forgotten") { root.live.resume(); fail("wifi_failed", true) }
      return
    }
    if (["install", "upgrade", "reinstall", "restore", "resume-restore", "dismiss"].includes(op)) {
      Qt.callLater(root.reset)
      return
    }
    if (!last) return fail("invalid_response")
    if (op === "scan" && events[0].event === "job") {
      const job = Protocol.job(events)
      if (!job) return fail("invalid_response")
      if (job.page === "restored") root.live.disassociate(events[0].device)
      if (["installing", "restoring"].includes(job.page)) root.live.suspend()
      else root.live.resume()
      jobRecovery = job.recoveryKey
      jobId = job.id
      device = events[0].device
      firmware = job.firmware
      synced = job.synced
      step = job.step
      failure = job.error
      page = job.page
      acknowledged = false
    } else if (op === "scan") {
      scanned(last)
    } else if ((op === "info" || op === "sync") && Protocol.device(last)) {
      if (pending.includes(last.device)) return fail("restore_pending")
      if (root.live.device && root.live.device !== last.device) return fail("wrong_device")
      const original = last.stock === true
      if (op === "sync" && (last.device !== savedId || original)) return fail("wrong_device", true)
      stockKey = original ? last.recoveryKey : ""
      firmware = last.firmware
      freeHeap = custom ? last.freeHeap : 0
      device = last.device
      if (!custom) { page = "verified"; return }
      if (savedId !== device) selectDisplay(device)
      wifiSaved = last.wifiSaved === true
      foundId = foundIp = ""
      updateRequired = false
      page = paired && op === "info" ? "verified" : "dashboard"
      if (wifiSaved && !paired) discover()
      synced = last.synced && Protocol.brightness(last.brightness)
        && (op !== "sync" || brightness === last.brightness)
      if (!synced) return fail("sync_unconfirmed", true)
      brightness = last.brightness
      lastSync = { device: device, firmware: firmware, brightness: brightness, time: Date.now() }
      if (history.path) history.setText(JSON.stringify(lastSync))
    } else if (op === "prepare" && proc.target === recoveryTarget && Protocol.prepared(last, device, recoveryKey)) {
      recoveryKeys = recoveryKeys.concat(recoveryKey)
      page = "verified"
    } else if (op === "test-install" && targetMatches && recoveryReady && Protocol.verified(last, true, true, recoveryKey)) {
      acknowledged = false
      page = opened ? "reviewInstall" : "ready"
    } else if (op === "rehearse" && proc.target === recoveryTarget && recoveryReady && Protocol.verified(last, true, false, recoveryKey)) {
      step = null
      checkedTarget = recoveryTarget
      if (resume && !opened) cancelReview()
      else page = resume ? "review" : "ready"
    } else fail("invalid_response")
  }

  onOpenedChanged: {
    prompt = ""
    sharing = false
    acknowledged = false
    if (!opened) {
      cancelOta()
      if (reviewing) cancelReview()
    }
    // A reconnected adapter can reuse the same tty number. Do not treat an
    // earlier result as a new verification when starting another session.
    if (!opened) return
    const keepLive = (root.live.online || root.live.otaUpdating) && !pending.length && !jobId && !programming
    // A passive scan already in flight will populate the reset dashboard.
    if (operation && !(keepLive && operation === "scan")) {
      rescanAfterExit = true
      page = "search"
    } else reset(keepLive)
  }

  // No polling when idle. Only detect adapters, never restart them on hotplug.
  Timer {
    running: (root.opened || root.programming) && !root.operation && root.prompt !== "wifiOn" &&
      !["error", "failed", "restored", "installed"].includes(root.page)
    interval: root.programming ? 750 : 2500
    onTriggered: root.run(["scan"])
  }
  Process {
    id: proc
    environment: ({OMAVIBETV_URGENT: Commons.Color.bar.active.toString()})
    // Snapshot the pairing choice before the popup can close or reset.
    property bool remember: false
    property string target: ""
    property string secret: ""
    onStarted: {
      if (secret) write(secret + "\n")
      secret = ""
      stdinEnabled = false
    }
    property var events: []
    property bool invalid: false
    stdout: SplitParser {
      onRead: function(line) {
        if (!line) return
        if (line.length > (root.operation === "scan" && !proc.events.length ? 65536 : 8192) || proc.events.length >= 160) { proc.invalid = true; return }
        try {
          const e = JSON.parse(line)
          if (!e || typeof e.event !== "string") { proc.invalid = true; return }
          proc.events.push(e)
          if ((root.operation === "info" || root.syncBusy) && e.event === "retry") root.retrying = true
          if (root.operation === "rehearse" && Protocol.progress(e)) root.step = e
        } catch (_) { proc.invalid = true }
      }
    }
    onExited: function(code, status) {
      root.finished(code, status === 0)
      if (root.programming && !root.live.usbOwner) root.live.usbOwner = root
      else if (!root.programming && !root.operation && root.live.usbOwner === root) root.live.usbOwner = null
    }
  }
}
