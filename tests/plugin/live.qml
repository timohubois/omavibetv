import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons as Commons
import qs.Ui as Ui
import "plugin" as TV
import "plugin/Protocol.js" as Protocol

ShellRoot {
  id: root
  TV.Service { id: session }
  readonly property alias panel: keys.panel
  readonly property string phase: Quickshell.env("TV_LIVE_TEST")
  property int step: 0
  property bool rendering: false
  property bool capturedOta: false
  readonly property string ip: "192.168.1.50"
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("plugin/i18n") }
  TV.Maintenance { id: ui; live: session; opened: false }
  FileView {
    id: pin
    path: Quickshell.env("HOME") + "/.local/state/omarchy/settings/weather.json"
    printErrors: false
    blockWrites: true
  }
  FileView {
    id: weatherDelay
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/weather-delay"
    blockLoading: true
    blockWrites: true
    printErrors: false
  }
  FileView {
    id: editedDuringSave
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/edited-during-save"
    printErrors: false
    blockWrites: true
  }
  FileView {
    id: lockActions
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/lock-actions"
    printErrors: false
    blockLoading: true
  }
  FileView {
    id: browser
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/browser-request"
    printErrors: false
    blockWrites: true
    property double started: 0
    function request(number, refresh = true) {
      setText(String(number))
      started = Date.now()
      if (refresh) session.pump(true)
    }
  }
  Ui.PluginBarApi {
    id: testBar
    pluginId: "omavibetv"
    moduleName: pluginId
    foreground: Commons.Color.foreground
    background: Commons.Color.background
    barForeground: foreground
    urgent: Commons.Color.urgent
    fontFamily: Commons.Style.font.family
  }
  Window {
    visible: true; width: 380; height: frame.height
    Rectangle {
      id: frame
      color: Commons.Color.popups.background
      width: 380; height: panel.implicitHeight + 32
      TV.PanelContent { id: keys; x: 16; y: 16; width: 348; height: implicitHeight; manager: ui; translations: strings; bar: testBar }
    }
  }
  function button(text) {
    return panel.controls(panel, []).find(item => item.text === text)
  }
  function shows(item, text) {
    return item.visible && (item.text === text || Array.from(item.children).some(child => shows(child, text)))
  }
  function action(key) { return button(strings.t(key)) }
  function submitCode() {
    const field = panel.controls(panel, []).find(item => item.placeholderText === strings.t("code"))
    field.text = "012345"
    action("connect").clicked()
  }
  function openWorkspaces() {
    stepView("settings").clicked()
    action("workspaceSettings").clicked()
  }
  function modeMenu() { return stepView("displayMode") }
  function timeMenu() { return stepView("interval") }
  function choose(menu, value) {
    if (!menu.popupOpen) menu.open()
    if (!menu.options.some(o => o.value === String(value))) throw Error("Unavailable option")
    menu.value = String(value)
    menu.changed(menu.value)
    menu.close()
  }
  property real modeY: 0
  function toggle(key) { return panel.controls(panel, []).find(item => item.label === strings.t(key)) }
  function subline(key, description) {
    const row = toggle(key)
    return row?.description === description && row.Accessible.description === description && shows(row, description)
  }
  function viewSublines(...views) {
    return views.every(view => subline("view." + view, strings.t("hint.view." + view)))
  }
  // A stale mask can leave checked correct while the knob animates from the wrong side.
  function knobX(row) {
    const track = Array.from(row.children).find(c => c.knobSize !== undefined)
    for (const surface of track.children) {
      const knob = Array.from(surface.children).find(c => c.width === track.knobSize && c.height === track.knobSize)
      if (knob) return knob.mapToItem(track, 0, 0).x
    }
    throw Error("Missing switch knob")
  }
  function follows() { return ["followTheme", "followFont", "followClock"].map(key => toggle(key)) }
  function picker() { return panel.controls(panel, []).find(item => item.options?.length === 24) }
  function viewMenu() { return stepView("selectView") }
  function stepView(key) { return panel.controls(panel, []).find(item => item.Accessible.name === strings.t(key)) }
  function capture(name) {
    rendering = true
    shot.name = name
    shot.restart()
  }
  Timer {
    id: shot
    property string name
    // Let native switch and selection transitions finish before the screenshot.
    interval: Quickshell.env("TV_RENDER_DIR") ? 190 : 1
    onTriggered: frame.grabToImage(result => {
      const dir = Quickshell.env("TV_RENDER_DIR") || Quickshell.env("XDG_RUNTIME_DIR")
      if (!result.saveToFile(dir + "/" + shot.name + ".png")) Qt.quit()
      root.rendering = false
    })
  }
  function pass() {
    console.log("PASS: isolated live controls", phase)
    Qt.quit()
  }
  FileView {
    id: otaCase
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/ota-case"
    blockWrites: true
    printErrors: false
    function set(value) { setText(value); session.refresh() }
  }
  function reviewOta() {
    const field = panel.controls(panel, []).find(item => item.placeholderText === strings.t("ota.code"))
    if (!field || !field.password) throw Error("Missing private OTA code field")
    field.text = "01234-56789-abcdef-ghio" // I and O are not in the alphabet.
    if (action("ota.review")) throw Error("Accepted invalid code")
    field.text = "01234 56789-abcde fghjk"
    action("ota.review").clicked()
    const dialog = Array.from(keys.children).find(item => item.opened && item.selectedIndex !== undefined)
    if (!dialog || dialog.selectedIndex !== 0 || !dialog.message.includes("power") || !dialog.message.includes("89abcdef"))
      throw Error("Incorrect initial confirmation")
    return dialog
  }
  function testWifi() {
    const live = session
    switch (step) {
    case 0:
      if (!live.canSetAutoChecks) return
      if (Protocol.networkName("ff") || Protocol.networkName("00e280ae") !== ""
          || Protocol.networkName("3c623e") !== "<b>") return Qt.quit()
      live.setSessionLocked(false)
      live.start({device:"0123456789abcdef0123456789abcdef", ip:root.ip, token:"ab".repeat(32), brightness:47})
      ui.opened = true
      break
    case 1:
      if (!ui.online || !live.wifiReady || live.transmitting || !ui.port) return
      stepView("settings").clicked()
      break
    case 2:
      if (!live.wifiReady) return
      if (toggle("wifi").description !== "Studio & Café" || !toggle("wifi").checked) return Qt.quit()
      capture("wifi-settings")
      break
    case 3:
      action("forgetNetwork").clicked()
      if (!panel.confirming) return Qt.quit()
      panel.cancelDialog()
      toggle("wifi").clicked()
      live.setSessionLocked(true)
      if (panel.confirming || live.wifiBusy || !live.online) return Qt.quit()
      live.setSessionLocked(false)
      break
    case 4:
      if (!live.wifiReady || live.transmitting) return
      toggle("wifi").clicked()
      if (ui.prompt !== "wifiOff") return Qt.quit()
      panel.acceptDialog()
      break
    case 5:
      if (live.wifiBusy || !live.wifiPaused || ui.operation) return
      if (ui.online || !ui.paired || toggle("wifi").checked || action("forgetNetwork") || live.wifiName) return Qt.quit()
      toggle("wifi").clicked()
      if (ui.prompt !== "wifiOn") return Qt.quit()
      panel.acceptDialog()
      break
    case 6:
      if (ui.operation || live.transmitting) return
      if (ui.failure !== "wifi_failed" || !live.wifiPaused || live.suspended || !ui.paired) return Qt.quit()
      toggle("wifi").clicked()
      panel.acceptDialog()
      ui.opened = false
      ui.opened = true
      break
    case 7:
      if (!ui.dashboard || !ui.online || !live.wifiReady || live.transmitting || ui.operation) return
      if (ui.rescanAfterExit || ui.failure) return Qt.quit()
      stepView("settings").clicked()
      break
    case 8:
      if (!live.wifiReady) return
      if (!toggle("wifi").checked || live.wifiPaused || live.wifiName !== "Studio & Café") return Qt.quit()
      action("forgetNetwork").clicked()
      panel.acceptDialog()
      break
    case 9:
      if (live.wifiBusy || live.transmitting || !live.wifiReady) return
      if (!ui.paired || live.notice !== "wifiUnconfirmed") return Qt.quit()
      action("forgetNetwork").clicked()
      panel.acceptDialog()
      break
    case 10:
      if (live.wifiBusy || live.transmitting) return
      if (ui.paired || live.device || live.online || live.wifiName || live.notice !== "networkForgotten") return Qt.quit()
      return pass()
    }
    step++
  }
  function testGit() {
    const updates = session.pluginUpdates
    switch (step) {
    case 0:
      if (!session.canSetAutoChecks || updates.busy) return
      if (!updates.blocked || !session.autoChecks || updates.available) return Qt.quit()
      session.setSessionLocked(false)
      ui.opened = true
      break
    case 1:
      if (!updates.available) return
      action("plugin.available").clicked()
      if (!action("plugin.check") || !action("plugin.review") || !toggle("plugin.autoCheck").checked
          || !subline("plugin.autoCheck", strings.t("plugin.autoHint"))) return Qt.quit()
      capture("plugin-update")
      break
    case 2: {
      action("plugin.review").clicked()
      const dialog = Array.from(keys.children).find(item => item.opened && item.selectedIndex !== undefined)
      if (!dialog || dialog.selectedIndex !== 0 || !dialog.message.includes("Omarchy")) return Qt.quit()
      dialog.handleKey({key: Qt.Key_Return})
      if (!updates.available || panel.confirming) return Qt.quit()
      action("plugin.review").clicked()
      panel.acceptDialog()
      break
    }
    case 3:
      if (updates.busy) return
      if (updates.state !== "restart" || !shows(panel, strings.t("plugin.restart"))) return Qt.quit()
      return pass()
    }
    step++
  }
  function testUpdates() {
    const live = session
    switch (step) {
    case 0:
      if (live.pluginUpdates.state !== "offlineInstall") return
      live.setSessionLocked(false)
      ui.opened = true
      break
    case 1:
      action("updates").clicked()
      if (!shows(panel, strings.t("plugin.offlineInstall")) || action("plugin.check") || action("ota.request")) return Qt.quit()
      panel.back()
      live.start({device:"0123456789abcdef0123456789abcdef", ip:root.ip, token:"ab".repeat(32), brightness:47})
      break
    case 2:
      if (!live.online || live.transmitting || live.queue.length) return
      ui.reset(true)
      break
    case 3:
      if (!ui.online) return
      stepView("settings").clicked()
      action("updates").clicked()
      if (action("ota.request") || live.updateNotice) return Qt.quit()
      otaCase.set("usb")
      break
    case 4:
      if (live.firmwareUpdate !== "usb") return
      if (!shows(panel, strings.t("ota.usb")) || !action("manage") || action("ota.request")) return Qt.quit()
      panel.back()
      panel.back()
      action("ota.usbTitle").clicked()
      otaCase.set("invalid")
      break
    case 5:
      if (live.firmwareUpdate !== "unknown") return
      if (action("ota.request")) return Qt.quit()
      otaCase.set("available")
      break
    case 6:
      if (!live.otaEligible) return
      panel.back()
      action("ota.available").clicked()
      live.usbOwner = ui
      ui.requestOta()
      if (live.otaBusy || action("ota.request")) return Qt.quit()
      live.usbOwner = null
      otaCase.set("delayed")
      step = 60
      return
    case 60:
      if (!live.otaEligible || live.transmitting || live.queue.length) return
      action("ota.request").clicked()
      break
    case 61:
      if (!live.otaBusy) return Qt.quit()
      panel.back()
      break
    case 62:
      if (live.otaBusy || live.transmitting || live.queue.length) return
      if (ui.otaCodeReady) return Qt.quit()
      action("ota.available").clicked()
      otaCase.set("available")
      step = 63
      return
    case 63:
      if (live.transmitting || live.queue.length) return
      action("ota.request").clicked()
      step = 7
      return
    case 7:
      if (!ui.otaCodeReady) return
      if (Quickshell.env("TV_RENDER_DIR") && !capturedOta) {
        capturedOta = true
        capture("firmware-update")
        return
      }
      reviewOta().handleKey({key: Qt.Key_Return})
      if (ui.otaCodeReady || panel.confirming || live.otaBusy) return Qt.quit()
      action("ota.request").clicked()
      break
    case 8:
      if (!ui.otaCodeReady) return
      reviewOta()
      live.setSessionLocked(true)
      panel.acceptDialog()
      if (ui.otaCodeReady || panel.confirming || live.otaBusy) return Qt.quit()
      live.setSessionLocked(false)
      otaCase.set("recovery")
      break
    case 9:
      if (!live.otaEligible || live.transmitting || live.queue.length) return
      action("ota.request").clicked()
      break
    case 10:
      if (live.otaBusy) return
      if (ui.otaCodeReady || live.otaNotice !== "ota.recovery") return Qt.quit()
      otaCase.set("unconfirmed")
      break
    case 11:
      if (!live.otaEligible || live.transmitting || live.queue.length) return
      action("ota.request").clicked()
      break
    case 12:
      if (!ui.otaCodeReady) return
      reviewOta().confirmed()
      if (!live.otaUpdating || !live.suspended || ui.online || ui.otaCodeReady) return Qt.quit()
      // The service owns the upload; dismissing the panel does not cancel it.
      ui.opened = false
      break
    case 13:
      if (live.otaBusy || !live.online || live.transmitting) return
      if (live.otaNotice !== "ota.unconfirmed") return Qt.quit()
      ui.opened = true
      otaCase.set("done")
      break
    case 14:
      if (!ui.online || !live.otaEligible || live.transmitting || live.queue.length) return
      action("ota.available").clicked()
      if (!shows(panel, strings.t("ota.unconfirmed"))) return Qt.quit()
      action("ota.request").clicked()
      break
    case 15:
      if (!ui.otaCodeReady) return
      const dialog = reviewOta()
      dialog.handleKey({key: Qt.Key_Right})
      dialog.handleKey({key: Qt.Key_Return})
      if (!live.otaUpdating) return Qt.quit()
      break
    case 16:
      if (live.otaBusy || !live.online || live.firmwareUpdate !== "current") return
      if (live.suspended || live.otaNotice !== "ota.done" || !shows(panel, strings.t("ota.done"))
          || action("ota.request")) return Qt.quit()
      return pass()
    }
    step++
  }
  Timer {
    interval: 45; repeat: true; running: true
    onTriggered: {
      const live = session, store = live.storage
      if (ui.operation || store.operation || root.rendering) return
      console.log(root.phase, root.step, ui.page, ui.failure, live.notice, store.failure)
      if (root.phase === "wifi-controls") return root.testWifi()
      if (root.phase === "git-update") return root.testGit()
      if (root.phase === "updates") return root.testUpdates()
      switch (root.step) {
      case 0:
        const widget = Qt.createComponent("plugin/BarWidget.qml")
        // Offscreen Qt has no layer shell; render the real panel content in a Window instead.
        if (widget.status !== Component.Ready && !widget.errorString().includes("No PanelWindow backend")) {
          console.log(widget.errorString()); return Qt.quit()
        }
        // Services can recall before the first widget supplies the lock state.
        if (root.phase === "restore") {
          if (!live.online || live.transmitting || live.queue.length) return
          if (!live.shared.includes("system") || !live.feedsPaused || live.frames.system) return Qt.quit()
          live.enqueue("system")
          if (live.transmitting || live.queue.length) return Qt.quit()
        }
        live.setSessionLocked(false)
        if (!["0.9.3-dev", "0.9.4-dev", "0.9.5-dev"].every(v => Protocol.keepsSettings(v) && Protocol.supportsModes(v))
            || Protocol.omaVersion !== "1.0.0" || Protocol.upgradeable(Protocol.omaVersion)
            || !Protocol.keepsSettings("0.9.2-dev") || !Protocol.keepsSettings("0.9.1-dev") || !Protocol.keepsSettings("0.9.0-dev") || !Protocol.keepsSettings("0.8.9-dev") || !Protocol.keepsSettings("0.8.8-dev") || !Protocol.keepsSettings("0.8.7-dev") || !Protocol.keepsSettings("0.8.6-dev") || !Protocol.keepsSettings("0.8.5-dev") || !Protocol.keepsSettings("0.8.4-dev") || !Protocol.keepsSettings("0.8.3-dev") || !Protocol.keepsSettings("0.8.2-dev") || !Protocol.keepsSettings("0.8.1-dev") || !Protocol.keepsSettings("0.8.0-dev") || !Protocol.keepsSettings("0.7.0-dev") || !Protocol.keepsSettings("0.6.0-dev") || !Protocol.keepsSettings("0.5.0-dev") || !Protocol.keepsSettings("0.4.0-dev") || !Protocol.keepsSettings("0.3.0-dev")
            || !Protocol.upgradeable("0.4.0-dev") || !Protocol.upgradeable("0.2.0-dev") || Protocol.keepsSettings("0.2.0-dev")
            || Protocol.privateIp("<img>") || Protocol.privateIp("127.0.0.1") || Protocol.privateIp("10.0.0.098")) return Qt.quit()
        ui.opened = true
        break
      case 1:
        if (root.phase === "corrupt") {
          if (live.device || store.device || !store.unreadable || !ui.canPair
              || store.failure !== "secret_recall_failed" || !root.action("forgetUnreadable")) return Qt.quit()
          root.capture("unreadable")
          root.step = 190
          return
        }
        if (root.phase === "offline") {
          if (!ui.online || live.transmitting || live.queue.length) return
          live.share("weather", true)
          root.step = 210
          return
        }
        if (root.phase === "reconnect") {
          if (live.transmitting || live.queue.length) return
          if (!ui.paired || ui.online || store.device !== live.device || live.pendingClear.length
              || live.shared.join() !== "system" || root.action("connect")) return Qt.quit()
          root.action("enterAddress").clicked()
          const address = panel.controls(panel, []).find(item => item.placeholderText === strings.t("privateIpHint"))
          if (!address || root.action("requestCode") || root.action("reconnect")) return Qt.quit()
          address.text = "8.8.8.8"
          live.reconnect(address.text)
          if (live.transmitting || root.action("reconnect")) return Qt.quit()
          address.text = "192.168.1.51" // Wrong TV: never replace the remembered connection.
          root.action("reconnect").clicked()
          root.step = 211
          return
        }
        if (root.phase === "restore") {
          if (!ui.online || live.available !== 5) return
          if (store.device !== ui.savedId || live.shared.join() !== "system") return Qt.quit()
          ui.maintain()
          root.capture("maintenance")
          root.step = 30
          return
        }
        if (live.device || store.device || !ui.canPair) return Qt.quit()
        if (root.phase === "forgotten") {
          live.start({device:"0123456789abcdef0123456789abcdef", ip:root.ip, token:"ab".repeat(32), brightness:47})
          root.step = 50
          return
        }
        if (!ui.foundId) return
        ui.pairingBlocked = true
        ui.connectDisplay()
        if (ui.operation || root.action("connect")) return Qt.quit()
        ui.pairingBlocked = false
        if (!root.action("connect") || root.action("pairPhone")) return Qt.quit()
        root.capture("found")
        root.step = 31
        return
      case 31:
        ui.connectDisplay("8.8.8.8")
        if (ui.operation) return Qt.quit()
        root.action("connect").clicked()
        root.step = 32
        return
      case 32:
        if (ui.prompt !== "pair" || !ui.seconds || root.action("connect")) return Qt.quit()
        ui.pairCode("1234")
        if (ui.operation || store.saved || !root.toggle("remember")?.checked
            || !root.subline("remember", strings.t("rememberPairing"))) return Qt.quit()
        root.capture("pair")
        root.step = 2
        return
      case 2:
        root.toggle("remember").clicked()
        if (root.toggle("remember").checked) return Qt.quit()
        root.submitCode()
        break
      case 3:
        if (!ui.online || live.transmitting || live.queue.length) return
        if (store.saved || store.failure || !ui.dashboard || ui.recoverable.length || !live.phone || live.shared.length || live.available !== 1) return Qt.quit()
        const valid = Object.assign({event:"complete", device:live.device, ip:root.ip, brightness:47}, live.stateData)
        if (!Protocol.network(valid,live.device) || !live.hasViewPrefs || live.webPreview
            || !live.hasModes || live.mode !== 0 || root.modeMenu()?.value !== "0" || root.timeMenu()
            || root.modeMenu().options.length !== 1 || root.viewMenu() || root.action("remote") || root.action("workspaceSettings")
            || [{mode:-1}, {mode:3}, {mode:1.5}, {mode:2}, {rotation:10}, {viewToken:0}, {viewToken:2147483648},
                {viewToken:1.5}, {workspaceSeconds:0}, {workspaceSeconds:15}, {layouts:[1,2,3,4]}, {intervals:[5,60,10,5]}, {visible:[7,3,7,0]}, {visible:[1,4,7,1]},
                {resumeIntervals:[5,0,10,5]}, {resumeIntervals:[5,10,15]}, {resumeIntervals:[1,5,10,15]},
                {lockFollow:1}, {locked:0}, {saveFailed:"no"},
                {colors:"0".repeat(29)}, {colors:"1".repeat(29)+"x"}, {viewIndex:0}, {viewCount:129}, {viewKind:3}, {duo:1}, {preview:"yes"},
                {webRequest:99999}, {webRequest:1000000}, {webRequest:123456.5}, {webRequest:"123456"}, {webSession:1}, {sessionPreview:"yes"}]
               .some(bad => Protocol.network(Object.assign({}, valid, bad),live.device))) return Qt.quit()
        const power = root.stepView("screenPower")
        if (root.toggle("lockFollow") || !power.checked || !power.interactive || live.locked) return Qt.quit()
        keys.moveRequested(1, 0)
        const gear = root.stepView("settings")
        if (!gear || gear.tooltipText || panel.cursor !== gear || ui.level !== 47 || power.parent !== gear.parent || power.x <= gear.x) return Qt.quit()
        keys.moveRequested(1, 0)
        if (panel.cursor !== power) return Qt.quit()
        keys.moveRequested(-1, 0)
        keys.activateRequested(0)
        const theme = Quickshell.env("TV_TEST_THEME") === "catppuccin-latte" ? "Catppuccin Latte" : "Tokyo Night"
        if (!panel.settings || !root.action("workspaceSettings") || !root.toggle("lockFollow")?.checked
            || !root.subline("lockFollow", strings.t("lockHint"))
            || !["Theme", "Font", "Clock"].every((key, i) => root.subline("follow" + key,
              strings.t("followValue").arg([theme, "JetBrains Mono", strings.t("hour12")][i])))) return Qt.quit()
        keys.height = 180
        root.step = 241
        return
      case 241: {
        if (!panel.scrollable) return Qt.quit()
        panel.cursor = root.toggle("lockFollow")
        for (const source of live.sources) {
          keys.moveRequested(0, 1)
          const row = root.toggle("share." + source)
          if (panel.cursor !== row || !root.subline("share." + source, strings.t("shareSummary." + source))) return Qt.quit()
          const y = row.mapToItem(keys, 0, 0).y
          if (y < 0 || y + row.height > keys.height) return Qt.quit()
        }
        if (panel.cursor.mapToItem(keys, 0, 0).y >= panel.cursor.mapToItem(panel, 0, 0).y) return Qt.quit()
        keys.height = Qt.binding(() => keys.implicitHeight)
        const gear = panel.settingsButton
        root.action("remote").clicked()
        keys.closeRequested()
        if (!panel.settings || panel.cursor !== root.action("remote")) return Qt.quit()
        keys.closeRequested()
        if (!panel.home || panel.cursor !== gear) return Qt.quit()
        live.setSessionLocked(true)
        live.setSessionLocked(true) // Same transition from another monitor.
        root.step = 130
        return
      }
      case 130:
        if (!live.locked) return
        if (panel.previewReady || root.action("overview") || root.action("workspaceSettings") || root.toggle("rotation")
            || !root.stepView("screenPower").checked || !root.shows(panel, strings.t("screenLocked"))) return Qt.quit()
        root.stepView("settings").clicked()
        root.toggle("lockFollow").clicked()
        panel.back()
        break
      case 131:
        if (live.lockFollow || live.locked) return
        if (!root.action("overview") || !live.power) return Qt.quit()
        live.setSessionLocked(false)
        live.setSessionLocked(true)
        if (live.transmitting || live.queue.length) return Qt.quit()
        break
      case 132:
        if (live.transmitting || live.queue.length) return
        if (live.locked || !live.power) return Qt.quit()
        root.stepView("settings").clicked()
        if (!root.subline("lockFollow", strings.t("lockIgnored"))) return Qt.quit()
        root.toggle("lockFollow").clicked()
        panel.back()
        break
      case 133:
        if (!live.locked) return
        panel.cursor = root.stepView("screenPower")
        panel.activate()
        break
      case 134:
        if (live.power) return
        live.setSessionLocked(false)
        break
      case 135:
        if (live.locked) return
        if (live.power || root.stepView("screenPower").checked || !root.shows(panel, strings.t("screenOff").toUpperCase())
            || root.action("overview") || root.modeMenu() || root.stepView("brightness") || panel.previewReady || panel.height > 320) return Qt.quit()
        root.capture("off")
        root.step = 201
        return
      case 201:
        root.stepView("screenPower").toggled()
        root.step = 136
        return
      case 136:
        if (!live.power || live.transmitting || live.queue.length) return
        lockActions.reload()
        if (lockActions.text() !== "0110") return Qt.quit()
        live.accept(Object.assign({ip:root.ip, brightness:47}, live.stateData, {firmware:"0.9.0-dev"}), "status")
        if (!live.hasModes || !root.modeMenu()) return Qt.quit()
        live.accept(Object.assign({ip:root.ip, brightness:47}, live.stateData,
          {firmware:"0.8.9-dev", mode:undefined, viewToken:undefined, workspaceSeconds:undefined}), "status")
        if (!live.supportsLock || !live.lockFollow) return Qt.quit()
        if (live.hasModes || root.modeMenu() || !root.shows(panel, strings.t("updateModes"))) return Qt.quit()
        // A status from an older display retires the lock capability.
        live.accept({ip:root.ip, brightness:47, firmware:"0.8.7-dev", rotation:10, available:1}, "status")
        live.setSessionLocked(true)
        live.setSessionLocked(false)
        root.stepView("settings").clicked()
        if (live.transmitting || root.toggle("lockFollow") || live.hasModes || live.resumeInterval(4) !== 15) return Qt.quit()
        panel.back()
        if (!root.button("10s")?.selected || !root.toggle("rotation").checked) return Qt.quit()
        root.openWorkspaces()
        if (root.button("10s") || root.action("advanceOnVisit")) return Qt.quit()
        panel.back()
        panel.back()
        live.pump(true)
        break
      case 137:
        if (!live.supportsLock || live.transmitting || live.queue.length) return
        live.control({op: "view", workspace: 4})
        ui.prompt = "system"
        if (!panel.confirming || !panel.dialogMessage() || live.shared.length) return Qt.quit()
        panel.acceptDialog()
        live.share("agents", true)
        live.enqueue("weather") // Must not request a disabled feed.
        ui.adjust(35)
        ui.adjust(40)
        root.step = 4
        return
      case 4:
        if (!ui.online || live.available !== 5 || !live.unavailable.includes("agents") || live.confirmed !== 40) return
        if (live.shared.includes("weather") || root.action("remote")
            || !root.shows(panel, strings.t("enableWorkspaces").arg(strings.t("weather")))
            || !root.shows(panel, strings.t("unavailable").arg(strings.t("share.agents")))) return Qt.quit()
        if (!panel.previewReady) return
        root.capture("unavailable")
        root.step = 38
        return
      case 38:
        root.stepView("settings").clicked()
        root.action("remote").clicked()
        if (!root.action("replaceBrowser")) return Qt.quit()
        root.action("replaceBrowser").clicked()
        if (!panel.confirming || !panel.dialogMessage()) return Qt.quit()
        ui.prompt = ""
        root.toggle("webPreview").clicked()
        if (live.webPreview || !panel.confirming || !panel.dialogMessage().includes("unencrypted HTTP")
            || panel.dialogAction() !== strings.t("allowPreview")) return Qt.quit()
        ui.prompt = ""
        if (live.webPreview) return Qt.quit()
        root.toggle("webPreview").clicked()
        panel.acceptDialog()
        root.step = 60
        return
      case 60:
        if (!live.webPreview) return
        if (!root.toggle("webPreview").checked || panel.confirming
            || !root.subline("webPreview", strings.t("webPreviewHint"))) return Qt.quit()
        root.capture("web-preview")
        break
      case 61:
        panel.cursor = root.toggle("webPreview")
        browser.request(100000)
        root.step = 110
        return
      case 110:
        if (live.webRequest !== 100000) return
        if (panel.section !== "remote" || panel.cursor !== root.toggle("webPreview") || panel.confirming
            || !root.shows(panel, strings.t("browserRequest").arg("100000")) || root.action("replaceBrowser")
            || !root.action("declineSession") || root.toggle("sessionPreview")) return Qt.quit()
        root.capture("request-remote")
        break
      case 111:
        root.action("allowSession").clicked()
        if (panel.confirming) return Qt.quit()
        break
      case 112:
        if (!live.webSession) return
        if (live.webRequest || root.action("allowSession") || !root.toggle("webPreview").checked
            || root.toggle("sessionPreview").checked || !root.action("endSession")) return Qt.quit()
        root.toggle("sessionPreview").clicked()
        if (!panel.confirming || !panel.dialogMessage().includes("temporary browser session")
            || !panel.dialogMessage().includes("unencrypted HTTP") || panel.dialogAction() !== strings.t("allowPreview")) return Qt.quit()
        ui.prompt = ""
        if (live.sessionPreview || live.transmitting) return Qt.quit()
        root.toggle("sessionPreview").clicked()
        panel.acceptDialog()
        break
      case 113:
        if (!live.sessionPreview) return
        if (!live.webPreview || !root.toggle("sessionPreview").checked
            || !root.subline("sessionPreview", strings.t("sessionPreviewHint"))) return Qt.quit()
        root.capture("temporary-session")
        break
      case 114:
        root.toggle("sessionPreview").clicked()
        if (panel.confirming) return Qt.quit()
        break
      case 115:
        if (live.sessionPreview) return
        if (!live.webPreview || !live.webSession) return Qt.quit()
        root.action("endSession").clicked()
        break
      case 116:
        if (live.webSession) return
        if (root.toggle("sessionPreview") || root.action("endSession") || !live.phone || !live.webPreview) return Qt.quit()
        live.control({op:"webPreview", client:"session", enabled:true})
        if (live.transmitting) return Qt.quit()
        root.toggle("webPreview").clicked()
        if (panel.confirming) return Qt.quit()
        root.step = 62
        return
      case 62:
        if (live.webPreview) return
        panel.back()
        if (!panel.settings || panel.cursor !== root.action("remote")) return Qt.quit()
        panel.back()
        if (!panel.home || root.action("weather") || root.stepView("nextView") || panel.cursor !== root.stepView("settings")) return Qt.quit()
        panel.cursor = root.action("overview")
        keys.moveRequested(1, 0) // Agents is unavailable. Skip it but never leave the row.
        keys.moveRequested(1, 0)
        if (panel.cursor !== root.action("system") || live.workspace !== 1) return Qt.quit()
        keys.moveRequested(0, -1)
        if (panel.cursor !== root.stepView("settings")) return Qt.quit()
        keys.moveRequested(0, 1)
        if (panel.cursor !== root.action("overview")) return Qt.quit()
        const tabs = ["overview", "agents", "system", "weather"]
        const glyphs = tabs.map(key => root.action(key)?.iconText)
        if (!glyphs[0] || root.action("overview").Accessible.name !== strings.t("overview")) return Qt.quit()
        root.openWorkspaces()
        const icons = tabs.map(key => root.action(key).iconText)
        if (icons[0] !== glyphs[0] || !icons.every((icon, i) => !!icon && icons.indexOf(icon) === i)) return Qt.quit()
        if (panel.cursor !== root.action("overview") || root.button("Save workspace") || root.action("cancel")) return Qt.quit()
        // Vertical movement visits selected choices, horizontal movement edits only on Enter.
        panel.moveCursor(0, 1)
        if (panel.cursor !== root.action("auto") || root.toggle("view.clock")) return Qt.quit()
        panel.moveCursor(1, 0)
        if (panel.cursor !== root.action("focus") || panel.cursor.selected) return Qt.quit()
        panel.activate()
        if (!panel.cursor.selected || !live.savingViews) return Qt.quit()
        panel.back()
        if (panel.cursor !== root.action("workspaceSettings")) return Qt.quit()
        panel.activate()
        if (!root.action("focus").selected) return Qt.quit()
        // Returning to the original value before dispatch must not write flash.
        root.action("duo").clicked()
        if (!root.viewSublines("clock", "agentLimits", "weather")) return Qt.quit()
        root.action("auto").clicked()
        if (!root.action("auto").selected || live.savingViews || root.toggle("view.clock")) return Qt.quit()
        root.capture("workspace-overview")
        break
      case 63:
        const weatherX = root.knobX(root.toggle("view.weather"))
        for (const [tab, views] of [["agents", ["limits", "details"]], ["system", ["cpu", "memory", "network"]], ["weather", ["current", "forecast"]]]) {
          root.action(tab).clicked()
          if (!root.viewSublines(...views)) return Qt.quit()
          root.action("overview").clicked()
          const row = root.toggle("view.weather")
          if (!row.checked || root.knobX(row) !== weatherX || live.savingViews) return Qt.quit()
        }
        root.action("weather").clicked()
        if (!root.action("weather").selected || root.button("15s") || root.action("keepSelected") || live.workspace !== 1
            || !root.shows(panel, strings.t("enableWorkspaces").arg(strings.t("weather")))) return Qt.quit()
        root.action("focus").clicked()
        root.toggle("view.forecast").clicked()
        if (root.toggle("view.current") || root.toggle("view.forecast").checked) return Qt.quit()
        root.capture("workspace-hidden")
        break
      case 64:
        if (live.savingViews) return
        if (!live.online || live.stateData.layouts[3] || live.notice !== "error.settings_save_failed"
            || !root.action("auto").selected || !root.toggle("view.forecast").checked) return Qt.quit()
        root.capture("workspace-failure")
        break
      case 65:
        if (live.savingViews || !live.online || live.stateData.layouts[3]) return Qt.quit()
        root.action("focus").clicked()
        break
      case 66:
        if (!live.writingViews) return
        // Newer edits must survive the first acknowledgement, a target change and Back.
        root.toggle("view.forecast").clicked()
        root.action("overview").clicked()
        root.action("weather").clicked()
        if (!root.action("focus").selected || root.toggle("view.forecast").checked) return Qt.quit()
        panel.back()
        if (!panel.settings || !live.savingViews) return Qt.quit()
        panel.back()
        editedDuringSave.setText("done")
        break
      case 67:
        if (live.savingViews) return
        if (!panel.home || panel.cursor !== root.stepView("settings") || live.workspace !== 1
            || live.stateData.layouts.join() !== "0,0,0,1" || live.stateData.intervals.join() !== "0,15,10,15"
            || live.stateData.visible.join() !== "7,3,7,1") return Qt.quit()
        root.step = 39
        return
      case 39:
        panel.section = "settings"
        live.weatherSettings({})
        if (live.weatherMinutes !== 15) return Qt.quit()
        live.weatherSettings({refreshMinutes:"5", unit:"metric"})
        if (live.weatherMinutes !== 5 || live.weatherUnit !== "metric") return Qt.quit()
        const weather = root.toggle("share.weather")
        if (weather.checked) return Qt.quit()
        weather.clicked()
        if (!panel.confirming || !keys.blocked || !["geo.omarchy.org", "Open-Meteo", "unencrypted"].every(s => panel.dialogMessage().includes(s))) return Qt.quit()
        root.capture("weather-confirm")
        root.step = 141
        return
      case 141:
        ui.prompt = ""
        const weatherRow = root.toggle("share.weather")
        if (weatherRow.checked || live.shared.includes("weather") || keys.blocked) return Qt.quit()
        weatherRow.clicked()
        panel.acceptDialog()
        root.step = 96
        return
      case 96:
        if (!live.unavailable.includes("weather")) return
        if (!live.online || live.invalidWeatherCity || live.frames.weather || !root.toggle("share.weather").checked) return Qt.quit()
        live.enqueue("weather")
        break
      case 97:
        if (!live.frames.weather) return
        if (live.frames.weather.value.place !== "Detected" || live.unavailable.includes("weather")) return Qt.quit()
        if (root.shows(panel, "Open-Meteo (CC BY 4.0) · Rounded temperatures and adapted icons.")
            || root.button("Open-Meteo") || root.button("CC BY 4.0")) return Qt.quit()
        pin.setText(JSON.stringify({name:"Example", latitude:0, longitude:0}))
        live.enqueue("agents")
        root.step = 40
        return
      case 40:
        if (live.available !== 15) return
        if (live.frames.weather?.value.place !== "Example") return
        if (live.invalidWeatherCity || !live.frames.agents) return Qt.quit()
        root.capture("sharing")
        break
      case 41:
        panel.section = "controls"
        root.step = 44
        return
      case 44:
        if (!panel.previewReady) return
        if (root.modeMenu().value !== "0" || root.timeMenu() || !root.viewMenu()) return Qt.quit()
        if (Quickshell.env("TV_PREVIEW_HELPER") && !root.viewMenu().options.some(o => o.label === "Clock + Weather")) return Qt.quit()
        root.capture("overview")
        root.step = 75
        return
      case 75:
        const agents = root.action("agents")
        if (!agents) return Qt.quit()
        agents.clicked()
        root.step = 42
        return
      case 42:
        if (live.workspace !== 2 || !panel.previewReady) return
        if (live.viewCount !== 5 || !root.stepView("previousView")) return Qt.quit()
        live.toggleRotation()
        root.step = 74
        return
      case 74:
        if (!live.rotationSeconds || !panel.previewReady) return
        if (root.modeMenu().value !== "2" || root.timeMenu().value !== "10" || root.timeMenu().options.some(o => o.value === "15")) return Qt.quit()
        root.stepView("nextView").clicked()
        root.step = 43
        return
      case 43:
        if (live.viewIndex !== 2) return
        if (live.workspace !== 2 || live.rotationSeconds !== 10 || live.stateData.intervals[1] !== 15 || live.mode !== 2) return Qt.quit()
        if (!panel.previewReady) return
        if (root.action("remote") || root.action("workspaceSettings") || panel.controls(panel, []).some(item => item.tooltipText || item.tooltip)) return Qt.quit()
        root.modeY = root.modeMenu().mapToItem(panel,0,0).y
        panel.cursor = root.modeMenu()
        keys.moveRequested(1, 0)
        if (panel.cursor !== root.timeMenu()) return Qt.quit()
        keys.moveRequested(0, -1)
        if (panel.cursor !== root.viewMenu() || panel.cursor.value !== "2" || panel.cursor.options.length !== 5
            || root.shows(panel, "2 of 5") || panel.cursor.currentLabel() !== "Cursor · Monthly") return Qt.quit()
        keys.moveRequested(0, -1)
        if (panel.cursor !== root.action("agents")) return Qt.quit()
        panel.cursor = null
        root.capture("agents")
        root.step = 45
        return
      case 45:
        panel.cursor = root.viewMenu()
        panel.activate()
        root.step = 150
        return
      case 150:
        if (!panel.dropdownOpen) return
        if (!keys.blocked || root.viewMenu().menu.target !== 2) return Qt.quit()
        live.control({op:"view", workspace:3})
        break
      case 151:
        if (live.workspace !== 3 || !panel.previewReady) return
        const menu = root.viewMenu()
        if (!menu.popupOpen || menu.value !== "2" || menu.options.length !== 5 || live.mode !== 2) return Qt.quit()
        // Native Dropdown writes the chosen value before emitting changed.
        menu.value = "3"
        menu.changed("3")
        menu.close()
        break
      case 152:
        if (live.workspace !== 2 || !panel.previewReady || live.transmitting) return
        if (live.viewIndex !== 3 || live.mode !== 2 || keys.blocked || root.viewMenu().value !== "3") {
          console.log("unexpected direct selection", live.viewIndex, live.mode, keys.blocked, root.viewMenu().value, panel.displayed.target, panel.displayed.page)
          return Qt.quit()
        }
        // Rotation arrives while the old PNG is still visible. Static must
        // select that PNG, not page 1 of the newer workspace.
        live.accept(Object.assign({ip:root.ip, brightness:40}, live.stateData,
          {workspace:3, viewIndex:1, viewCount:2, viewToken:307}), "status")
        if (panel.displayed.target !== 2 || panel.displayed.page !== 3) {
          console.log("rotation replaced visible selection", panel.displayed.target, panel.displayed.page)
          return Qt.quit()
        }
        root.modeMenu().open()
        if (!keys.blocked || root.modeMenu().menu.frame.target !== 2) return Qt.quit()
        root.step = 203
        return
      case 203:
        if (!panel.previewReady || panel.displayed.target !== 3) return
        root.choose(root.modeMenu(), 0)
        root.step = 153
        return
      case 153:
        if (live.mode !== 0 || !panel.previewReady) return
        if (live.workspace !== 2 || live.viewIndex !== 3 || root.timeMenu()) return Qt.quit()
        root.capture("static")
        break
      case 154:
        root.choose(root.modeMenu(), 1)
        break
      case 155:
        if (live.mode !== 1) return
        if (live.rotationSeconds || root.timeMenu().value !== "15" || root.timeMenu().options.some(o => o.value === "60")) return Qt.quit()
        root.choose(root.timeMenu(), 5)
        break
      case 156:
        if (live.resumeInterval(2) !== 5 || !panel.previewReady) return
        if (root.timeMenu().value !== "5" || live.mode !== 1) return Qt.quit()
        root.openWorkspaces()
        if (root.action("advanceOnVisit") || root.action("keepSelected") || root.button("5s")) return Qt.quit()
        panel.back()
        panel.back()
        root.step = 204
        return
      case 204:
        if (!panel.previewReady) return
        root.capture("rotate-views")
        root.step = 157
        return
      case 157:
        // A menu that lost its list must not address an unrelated new page.
        if (!panel.previewReady) return
        root.viewMenu().clicked()
        break
      case 158:
        if (!panel.dropdownOpen || live.transmitting) return
        live.accept(Object.assign({ip:root.ip, brightness:40}, live.stateData, {viewToken:999}), "status")
        root.viewMenu().changed("4")
        root.viewMenu().close()
        if (live.transmitting || live.notice !== "settingRejected") return Qt.quit()
        // Now only the TV knows the supplied token is stale. Its rejection
        // must trigger a status refresh, without dropping the pairing.
        live.chooseView(live.selection, 4)
        break
      case 159:
        if (live.transmitting || live.viewToken === 999 || !panel.previewReady) return
        if (!live.online || live.viewIndex !== 3 || live.notice !== "settingRejected") return Qt.quit()
        root.choose(root.modeMenu(), 2)
        break
      case 160:
        if (live.mode !== 2) return
        root.choose(root.timeMenu(), 30)
        break
      case 161:
        if (live.workspaceSeconds !== 30) return
        if (root.timeMenu().value !== "30" || live.rotationSeconds !== 30) return Qt.quit()
        root.choose(root.timeMenu(), 10)
        root.step = 98
        return
      case 98:
        if (live.workspaceSeconds !== 10) return
        root.openWorkspaces()
        if (!root.action("advanceOnVisit").selected || root.button("5s")) return Qt.quit()
        root.action("keepSelected").clicked()
        if (!root.action("keepSelected").selected || live.viewEdits[2].interval !== 0) return Qt.quit()
        break
      case 99:
        if (live.savingViews) return
        if (live.stateData.intervals[1] !== 0 || live.resumeInterval(2) !== 5) return Qt.quit()
        root.action("advanceOnVisit").clicked()
        break
      case 100:
        if (live.savingViews) return
        if (!root.action("advanceOnVisit").selected || live.stateData.intervals[1] !== 5) return Qt.quit()
        root.capture("workspace-coordinated")
        root.step = 139
        return
      case 139:
        root.action("duo").clicked()
        if (!root.toggle("view.limits").checked || !root.toggle("view.details").checked) return Qt.quit()
        // Simulate the active workspace changing elsewhere while this editor is open.
        live.control({op:"view", workspace:3})
        root.step = 70
        return
      case 70:
        if (live.workspace !== 3) return
        if (!root.action("agents").selected || !root.action("duo").selected || root.button("15s")
            || !root.action("advanceOnVisit").selected || live.mode !== 2) return Qt.quit()
        root.capture("workspace-agents")
        break
      case 71:
        if (live.savingViews) return
        if (panel.home || !root.action("agents").selected || root.button("5s")) return Qt.quit()
        panel.back()
        panel.back()
        break
      case 72:
        if (live.savingViews) return
        if (!panel.home || live.stateData.layouts.join() !== "0,2,0,1" || live.stateData.intervals.join() !== "0,5,10,15"
            || live.stateData.visible.join() !== "7,3,7,1") return Qt.quit()
        root.openWorkspaces()
        if (!root.toggle("view.cpu").checked || !root.toggle("view.memory").checked || !root.toggle("view.network").checked) return Qt.quit()
        root.capture("workspace-system")
        break
      case 73:
        panel.back()
        if (!root.action("workspaceSettings")) return Qt.quit()
        panel.back()
        root.step = 46
        return
      case 46:
        if (live.workspace !== 3 || !panel.previewReady) return
        const label = Quickshell.env("TV_PREVIEW_HELPER") ? "CPU + Memory" : strings.t("numberedView").arg("1")
        if (root.viewMenu().currentLabel() !== label) return Qt.quit()
        root.capture("system")
        root.step = 76
        return
      case 76:
        root.action("weather").clicked()
        root.step = 47
        return
      case 47:
        if (live.workspace !== 4 || !panel.previewReady) return
        if (root.viewMenu() || root.stepView("nextView") || root.shows(panel, "1 of 1")) return Qt.quit()
        if (Quickshell.env("TV_PREVIEW_HELPER") && !root.shows(panel, "Current weather")) return Qt.quit()
        if (root.modeMenu().mapToItem(panel,0,0).y !== root.modeY) return Qt.quit()
        root.capture("weather")
        root.step = 5
        return
      case 5:
        weatherDelay.setText("start")
        live.enqueue("weather")
        root.step = 216
        return
      case 216:
        weatherDelay.reload()
        if (weatherDelay.text() !== "collecting") return
        live.share("weather", false)
        root.step = 217
        return
      case 217:
        if (live.transmitting || live.queue.length) return
        weatherDelay.reload()
        if (weatherDelay.text() === "collecting") return // FileView reload can finish on the next tick.
        if (!live.online || weatherDelay.text() !== "cancelled" || live.pendingClear.length
            || live.frames.weather || (live.available & 8)) {
          console.log("weather cancellation", live.online, weatherDelay.text(), live.pendingClear.length, !!live.frames.weather, live.available)
          return Qt.quit()
        }
        live.setSessionLocked(true)
        root.step = 218
        return
      case 218:
        if (live.transmitting || !live.locked) return
        live.enqueue("system")
        if (live.transmitting || live.queue.length) return Qt.quit()
        live.accept({ip:root.ip, brightness:40, locked:false}, "system")
        if (!live.transmitting) return Qt.quit() // Partial acknowledgement must relock.
        root.step = 219
        return
      case 219:
        if (live.transmitting || !live.locked) return
        live.setSessionLocked(false)
        root.step = 220
        return
      case 220:
        if (live.transmitting || live.queue.length) return
        if (!live.frames.system || live.locked) return Qt.quit()
        live.share("agents", false)
        live.control({op: "view", workspace: 3})
        live.togglePower()
        panel.section = "settings"
        if (root.follows().length !== 3 || !root.follows().every(t => t.checked)
            || root.picker() || root.button("Adwaita") || root.action("hour12")) return Qt.quit()
        root.capture("follow")
        root.step = 90
        return
      case 90:
        root.follows()[1].clicked()
        break
      case 91:
        if (live.fontOverride !== 0) return
        if (!live.follow || live.clock !== 0 || !root.button("JetBrains").selected || root.picker()) return Qt.quit()
        root.follows()[0].clicked()
        root.follows()[2].clicked()
        break
      case 92:
        if (live.follow || live.clock !== 12) return
        if (!root.action("hour12").selected || !root.picker() || !root.shows(panel, strings.t("saveFailed"))
            || !["Theme", "Font", "Clock"].every(key => root.subline("follow" + key, strings.t("followCustom")))) return Qt.quit()
        panel.cursor = root.picker()
        panel.activate()
        break
      case 93:
        if (!panel.editing || !root.picker().popupOpen) return
        if (!keys.blocked) return Qt.quit()
        panel.hover(root.toggle("share.system"))
        if (panel.cursor !== root.picker()) return Qt.quit()
        root.picker().close()
        root.picker().changed("Nord")
        root.button("Desk Mono").clicked()
        root.action("hour24").clicked()
        root.step = 6
        return
      case 6:
        if (live.clock !== 24) return
        if (root.button("Save display defaults") || root.shows(panel, strings.t("saveFailed"))) return Qt.quit()
        if (live.frames.weather || live.frames.agents) return Qt.quit()
        if (live.follow || live.clock !== 24 || live.fontOverride !== 2 || live.power || live.rotationSeconds !== 10
            || live.workspace !== 3 || live.available !== 5 || live.unavailable.length) return Qt.quit()
        if (root.picker().value !== "Nord" || !root.button("Desk Mono").selected || !root.action("hour24").selected) return Qt.quit()
        root.capture("display")
        root.step = 94
        return
      case 94:
        root.follows().forEach(t => t.clicked())
        break
      case 95:
        if (live.clock || live.fontOverride !== -1 || !live.follow) return
        if (root.picker() || root.button("Adwaita") || root.action("hour24")) return Qt.quit()
        root.step = 7
        return
      case 7:
        live.toggleRotation()
        live.step(-1)
        live.setMode(2, live.selection, 60)
        break
      case 8:
        if (live.notice !== "settingRejected") return
        if (!ui.online || live.mode !== 0 || live.rotationSeconds || live.workspace !== 1) return Qt.quit()
        live.control({op: "revoke", client: "phone"})
        panel.section = "remote"
        root.step = 80
        return
      case 80:
        if (!root.action("pairPhone")) return
        root.capture("web-start")
        root.step = 81
        return
      case 81:
        root.action("pairPhone").clicked()
        root.step = 9
        return
      case 9:
        if (!live.pairing || live.phone) return
        if (live.browserCode !== "123456") return Qt.quit()
        panel.section = "remote"
        if (root.action("pairPhone") || root.action("revokePhone") || root.action("haveCode") || root.toggle("webPreview")) return Qt.quit()
        panel.back()
        panel.section = "controls"
        if (root.action("workspaceSettings") || root.action("overview") || panel.previewReady) return Qt.quit()
        panel.section = "remote"
        root.capture("device")
        break
      case 10:
        live.control({op: "allow", client: "cancel"})
        panel.back()
        root.step = 180
        return
      case 180:
        if (live.pairing) return
        if (live.browserCode || !panel.settings || !root.toggle("remember") || root.toggle("remember").checked
            || !root.subline("remember", strings.t("rememberWhat"))) return Qt.quit()
        panel.cursor = root.toggle("remember")
        panel.activate()
        if (!panel.confirming || store.operation || ui.prompt !== "remember") return Qt.quit()
        root.capture("remember-confirm")
        break
      case 181:
        ui.prompt = "" // Cancel leaves the switch and credentials untouched.
        if (store.operation || store.device || root.toggle("remember").checked) return Qt.quit()
        panel.activate()
        panel.acceptDialog()
        if (store.operation !== "remember") return Qt.quit()
        break
      case 182:
        if (store.device || store.available || store.failure !== "secret_save_failed" || !ui.online) return Qt.quit()
        root.capture("remember-failed")
        break
      case 183:
        panel.back()
        root.stepView("settings").clicked()
        break
      case 184:
        if (!store.available || store.failure || !ui.online || !root.toggle("remember")) return Qt.quit()
        root.toggle("remember").clicked()
        panel.acceptDialog()
        break
      case 185:
        if (store.device !== ui.savedId || store.failure || !root.toggle("remember").checked
            || !root.subline("remember", strings.t("rememberWhat"))) return Qt.quit()
        root.capture("remembered")
        break
      case 186:
        return root.pass()
      case 210:
        if (live.transmitting || live.queue.length) return
        if (!live.frames.weather || live.available !== 13) return Qt.quit()
        live.failed({event:"error",code:"lan_failed"}, "status")
        live.share("weather", false)
        if (live.pendingClear.join() !== "weather" || live.shared.join() !== "system" || live.transmitting) return Qt.quit()
        return root.pass()
      case 211:
        if (live.transmitting) return
        if (ui.online || live.ip !== root.ip || !panel.reconnecting || live.notice !== "error.lan_failed"
            || store.device !== live.device || live.shared.join() !== "system") return Qt.quit()
        panel.controls(panel, []).find(item => item.placeholderText === strings.t("privateIpHint")).text = "192.168.1.52"
        root.action("reconnect").clicked()
        break
      case 212:
        if (live.transmitting || live.queue.length) return
        if (!ui.online || !panel.home || live.notice || !live.syncedAt || live.ip !== "192.168.1.52"
            || live.available !== 5 || !live.frames.system || live.frames.weather || store.device !== live.device) return Qt.quit()
        // A status in flight must not resurrect a clear cancelled by re-enabling the source.
        live.pump(true)
        live.share("system", false)
        live.share("system", true)
        break
      case 213:
        if (live.transmitting || live.queue.length) return
        if (!ui.online || live.available !== 5 || !live.frames.system || live.pendingClear.length) return Qt.quit()
        return root.pass()
      case 50:
        if (!live.online) return
        ui.selectDisplay(live.device)
        ui.page = "dashboard"
        root.capture("connected")
        break
      case 51:
        if (live.transmitting) return
        panel.visible = false
        browser.request(111111, false)
        panel.visible = true
        root.step = 120
        return
      case 120:
        if (!live.webRequest) return
        if (Date.now() - browser.started > 2000) return Qt.quit()
        keys.height = 180
        root.step = 221
        return
      case 221:
        if (!panel.scrollable || !root.shows(panel, strings.t("requestBelow").toUpperCase())) return Qt.quit()
        keys.height = Qt.binding(() => keys.implicitHeight)
        root.step = 222
        return
      case 222:
        if (live.webRequest !== 111111 || !panel.home || panel.cursor
            || !root.shows(panel, strings.t("browserRequest").arg("111111")) || !root.shows(panel, strings.t("checkRequest"))
            || panel.confirming || !root.action("allowSession") || !root.action("declineSession")) return Qt.quit()
        root.capture("request-home")
        root.step = 121
        return
      case 121:
        // A status in front of this click reports a different request.
        panel.cursor = root.action("allowSession")
        browser.request(222222)
        panel.activate()
        break
      case 122:
        if (live.transmitting || live.webRequest !== 222222) return
        if (panel.cursor === root.action("allowSession") || live.webSession || !panel.home) return Qt.quit()
        panel.cursor = root.action("allowSession")
        panel.moveCursor(-1, 0)
        if (panel.cursor !== root.action("declineSession")) return Qt.quit()
        panel.activate()
        break
      case 123:
        if (live.webRequest) return
        if (live.webSession || root.action("allowSession")) return Qt.quit()
        live.failed({event:"error",code:"lan_failed"},"status")
        if (live.online || !ui.paired || root.action("connect")) return Qt.quit()
        root.capture("retry")
        root.step = 52
        return
      case 52:
        live.setSessionLocked(true)
        root.action("retryConnection").clicked()
        break
      case 53:
        if (!live.online || !live.locked || live.transmitting) return
        // A browser can change this preference between desktop polls.
        live.accept(Object.assign({ip:root.ip, brightness:47}, live.stateData, {lockFollow:false, locked:false}), "status")
        if (live.transmitting) return Qt.quit()
        live.accept(Object.assign({ip:root.ip, brightness:47}, live.stateData, {lockFollow:true}), "status")
        if (!live.transmitting) return Qt.quit()
        root.step = 138
        return
      case 138:
        if (!live.locked || live.transmitting) return
        // A reboot can clear the desktop lock without a LAN failure.
        live.accept(Object.assign({ip:root.ip, brightness:47}, live.stateData, {locked:false}), "status")
        if (!live.transmitting) return Qt.quit()
        root.step = 140
        return
      case 140:
        if (!live.locked) return
        live.setSessionLocked(false)
        panel.section = "settings"
        root.step = 54
        return
      case 54:
        if (store.available || store.failure || root.toggle("remember") || !ui.online
            || !root.shows(panel, strings.t("remember")) || !root.shows(panel, strings.t("sessionOnly"))) return Qt.quit()
        root.capture("session")
        break
      case 55:
        panel.cursor = root.toggle("share.system")
        browser.request(333333, false) // Wait for the open panel’s regular poll.
        root.step = 124
        return
      case 124:
        if (!live.webRequest) return
        if (Date.now() - browser.started > 4500 || panel.section !== "settings" || panel.cursor !== root.toggle("share.system")
            || root.action("allowSession") || live.webRequest !== 333333) return Qt.quit()
        panel.back()
        root.action("allowSession").clicked()
        browser.started = Date.now()
        break
      case 125:
        if (live.webRequest !== 444444) return
        if (Date.now() - browser.started > 2000 || live.webSession || !ui.online || !root.action("allowSession")) return Qt.quit()
        root.action("allowSession").clicked()
        break
      case 126:
        if (!live.webSession) return
        root.stepView("settings").clicked()
        root.action("remote").clicked()
        if (live.phone || root.toggle("webPreview") || !root.toggle("sessionPreview")) return Qt.quit()
        root.toggle("sessionPreview").clicked()
        if (!panel.confirming) return Qt.quit()
        browser.request(0) // Session ended while the preview dialog was open.
        break
      case 127:
        if (live.webSession) return
        if (panel.confirming || root.toggle("sessionPreview") || live.sessionPreview) return Qt.quit()
        panel.back()
        panel.back()
        live.share("system", true)
        live.control({op:"revoke", client:"desktop"})
        root.step = 214
        return
      case 214:
        if (live.transmitting || live.queue.length) return
        // The TV revoked access but the reply was lost. Don't assume success until confirmed.
        if (!ui.paired || live.online || live.shared.join() !== "system") return Qt.quit()
        live.refresh()
        break
      case 215:
        if (live.transmitting) return
        if (ui.paired || live.device || live.notice !== "accessRevoked" || live.shared.length) return Qt.quit()
        root.step = 56
        return
      case 56:
        if (!ui.connectable) return
        root.capture("revoked")
        break
      case 57:
        return root.pass()
      case 30:
        if (!root.action("check") || !root.action("forgetWifi") || !root.action("unpair")) return Qt.quit()
        for (const key of ["device", "firmwareHeading", "reset"])
          if (!root.shows(panel, strings.t(key))) return Qt.quit()
        panel.back()
        root.stepView("settings").clicked()
        if (!root.toggle("remember")?.checked) return Qt.quit()
        root.toggle("remember").clicked()
        if (store.operation !== "forget-token") return Qt.quit()
        root.step = 187
        return
      case 190:
        root.action("forgetUnreadable").clicked()
        break
      case 191:
        if (live.device || store.saved || store.failure || root.action("forgetUnreadable")) return Qt.quit()
        return root.pass()
      case 187:
        if (!ui.online || store.failure !== "secret_forget_failed" || !root.toggle("remember")?.checked) return Qt.quit()
        root.capture("forget-failed")
        break
      case 188:
        root.toggle("remember").clicked()
        root.step = 167
        return
      case 167:
        if (!ui.online || store.device || store.failure || root.toggle("remember").checked) return Qt.quit()
        store.device = "12".repeat(16)
        if (root.toggle("remember") || !root.button(strings.t("forgetToken").arg("12121212"))) return Qt.quit()
        store.device = ""
        root.action("manage").clicked()
        panel.back()
        if (!panel.settings || panel.cursor !== root.action("manage")) return Qt.quit()
        ui.opened = false
        ui.opened = true
        if (!panel.home || !ui.online || ui.verifiedUsb || ui.operation !== "scan") return Qt.quit()
        root.step = 142
        return
      case 142:
        if (!ui.online || live.transmitting || live.queue.length) return
        ui.maintain()
        ui.check()
        if (!ui.paired || !live.suspended || ui.online) return Qt.quit()
        root.step = 34
        return
      case 34:
        if (!ui.online) return
        if (!ui.paired || live.suspended || ui.failure !== "port_busy" || !live.shared.includes("system")) return Qt.quit()
        ui.reset()
        root.step = 35
        return
      case 35:
        if (!ui.dashboard) return
        live.share("system", false)
        root.step = 20
        return
      case 20:
        if (live.available !== 1) return
        live.control({op: "revoke", client: "desktop"})
        break
      case 21:
        if (live.device || store.device) return
        if (root.action("connect") || root.action("forgetWifi") || !root.action("wifiConnect")
            || root.stepView("settings") || !root.action("manage")) return Qt.quit()
        root.action("manage").clicked()
        if (ui.dashboard) return Qt.quit()
        panel.back()
        if (panel.cursor !== root.action("manage")) return Qt.quit()
        panel.cursor = null
        root.capture("usb")
        root.step = 168
        return
      case 168:
        root.action("wifiConnect").clicked()
        if (!ui.sharing || !root.action("wifiConfirm") || !root.toggle("remember")?.checked || store.saved) return Qt.quit()
        root.capture("usb-consent")
        break
      case 169:
        panel.back()
        root.action("find").clicked()
        root.capture("address")
        break
      case 170:
        panel.back()
        root.step = 25
        return
      case 25:
        ui.sync()
        root.step = 26
        return
      case 26:
        if (!ui.foundId) return
        if (!root.action("connect") || root.action("wifiConnect") || ui.recoveryReady || ui.recoveryKey) return Qt.quit()
        root.action("connect").clicked()
        root.step = 24
        return
      case 24:
        if (!root.toggle("remember")?.checked || store.saved) return Qt.quit()
        root.submitCode()
        root.step = 22
        return
      case 22:
        if (!ui.online) return
        if (live.shared.length || store.device !== live.device || store.failure) return Qt.quit()
        ui.forgetWifi()
        if (ui.operation) return Qt.quit()
        panel.section = "settings"
        ui.maintain()
        root.action("forgetWifi").clicked()
        root.capture("reset-confirm")
        root.step = 171
        return
      case 171:
        root.step = 22
        panel.acceptDialog()
        break
      case 23:
        if (store.saved || ui.paired || ui.prompt !== "forgotten" || root.action("connect") || !root.action("wifiConnect")) return Qt.quit()
        return root.pass()
      }
      root.step++
    }
  }
}
