import QtQuick
import QtQuick.Layouts
import "components"
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui
import "Protocol.js" as Protocol

Column {
  id: root
  required property Maintenance model
  readonly property Service live: model.live
  required property QtObject strings
  property QtObject bar: null
  property bool scrollable: false
  signal closeRequested()
  signal reveal(Item item)
  readonly property bool dragging: remote.dragging
  property Item cursor: null
  property string section: "controls"
  readonly property var workspaces: ["overview", "agents", "system", "weather"].map(s => t(s))
  readonly property bool previewReady: remote.previewReady
  readonly property var pendingSources: root.live.unavailable.filter(s => s !== "weather" || !root.live.invalidWeatherCity)
  readonly property var displayed: remote.displayed
  readonly property var openPicker: settingsPage.themeMenu.popupOpen ? settingsPage.themeMenu : remote.openPicker
  readonly property bool dropdownOpen: !!openPicker
  readonly property bool editing: pairing.editing || updatesPage.editing || dropdownOpen
  property Item settingsButton: null
  // Reflow can move another row under a stationary pointer (Monitor does
  // the same for text-size changes). Don't let it take the keyboard cursor.
  Timer { id: reflow; interval: 300 }
  onImplicitHeightChanged: reflow.restart()
  function hover(item) {
    if (!reflow.running && !editing && !confirming && item.enabled) cursor = item
  }
  function restore(item) {
    if (!item?.visible || !item.enabled) return
    cursor = item
    Qt.callLater(() => { if (item && item === cursor && item.visible) reveal(item) })
  }
  signal editingFinished()
  readonly property bool entering: ["pair", "address"].includes(model.prompt)
  readonly property bool reconnecting: model.paired && model.prompt === "address"
  readonly property bool confirming: ["usbAccess", "phone", "replaceBrowser", "webPreview", "sessionPreview", "desktop", "forgetWifi", "wifiOff", "wifiOn", "forgetNetwork", "restart", "remember", "flash", "agents", "weather", "system", "pluginUpdate", "otaUpdate"].includes(model.prompt)
  readonly property bool updates: section === "updates"
  readonly property bool home: dashboard && section === "controls" && !entering
  readonly property bool updateEntry: !nested && !model.syncBusy && (dashboard || ["empty", "device"].includes(page))
  readonly property bool showUpdateNotice: updateEntry && !!live.updateNotice
  readonly property bool settings: dashboard && section === "settings"
  readonly property bool nested: entering || model.sharing || section !== "controls" || (!dashboard && !!model.savedId)
  onPageChanged: cursor = null
  onSectionChanged: {
    cursor = null
    model.prompt = ""
    if (section === "settings") root.live.storage.check()
    if (section !== "updates") model.cancelOta()
  }
  property string previousSection: "controls"
  function openUpdates() {
    previousSection = section
    section = "updates"
  }
  function back() {
    if (model.syncBusy || confirming) return
    if (dropdownOpen) { openPicker.close(); return }
    if (updates) {
      if (model.otaCodeReady) { model.cancelOta(); return }
      section = previousSection
      restore(section === "settings" ? settingsPage.updatesLink : updateLink.visible ? updateLink : maintenanceActions.updatesLink)
      return
    }
    if (entering) { model.prompt = ""; model.failure = ""; model.discover(); return }
    if (model.sharing) { model.sharing = false; return }
    if (reviewing) { model.cancelReview(); return }
    if (!dashboard) {
      if (model.savedId && ["device", "empty", "verified", "ready"].includes(page)) {
        model.back()
        if (dashboard) restore(settings ? settingsPage.maintenanceLink : usbMaintenance)
      } else closeRequested()
    } else if (section === "remote" || section === "workspaceSettings") {
      const target = section === "remote" ? settingsPage.remoteLink : settingsPage.workspacesLink
      section = "settings"
      restore(target)
    } else if (!home) {
      section = "controls"
      restore(settingsButton)
    } else closeRequested()
  }
  function cancelDialog() {
    if (model.prompt === "otaUpdate") model.cancelOta()
    model.prompt = ""
  }
  function acceptDialog() {
    const action = model.prompt
    if (!confirming) return
    if (action === "pluginUpdate") { model.updatePlugin(); model.prompt = ""; return }
    if (action === "otaUpdate") { updatesPage.confirm(); cancelDialog(); return }
    if (action === "usbAccess") { model.authorize(); return }
    if (action === "forgetWifi") { model.forgetWifi(); return }
    if (["wifiOn", "wifiOff", "forgetNetwork"].includes(action)) { model.confirmWifi(); return }
    model.prompt = ""
    if (action === "flash") model.confirm()
    else if (root.live.sources.includes(action)) root.live.share(action, true)
    else if (action === "remember") {
      if (model.online) root.live.storage.remember(root.live.device, root.live.ip, root.live.token)
    }
    else if (action === "webPreview") root.live.control({op: "webPreview", enabled: true})
    else if (action === "sessionPreview") root.live.control({op: "webPreview", client: "session", enabled: true})
    else if (action === "replaceBrowser") root.live.control({op: "allow", client: "phone"})
    else if (action === "restart") root.live.control({op: "restart", confirmed: true})
    else if (action === "desktop" || action === "phone") root.live.control({op: "revoke", client: action})
  }
  function dialogMessage() {
    const action = model.prompt
    if (root.live.sources.includes(action)) return t("hint." + action) + "\n\n" + t("shareHint")
    if (action === "usbAccess") return t("confirm.usbAccess").arg(model.port)
    if (action === "flash") return reviewWarning()
    if (action === "remember") return t("rememberHint")
    if (action === "otaUpdate") return t("confirm.otaUpdate").arg(root.live.device.slice(-8)).arg(Protocol.omaVersion)
    return confirming ? t("confirm." + action) : ""
  }
  function dialogAction() {
    if (model.prompt === "pluginUpdate" || model.prompt === "otaUpdate") return t("confirmUpdate")
    if (model.prompt === "usbAccess") return t("confirmAccess")
    if (model.prompt === "wifiOff") return t("turnOff")
    if (model.prompt === "wifiOn") return t("turnOn")
    if (model.prompt === "forgetNetwork") return t("forget")
    if (root.live.sources.includes(model.prompt)) return t("enableSharing")
    if (model.prompt === "webPreview" || model.prompt === "sessionPreview") return t("allowPreview")
    // ConfirmDialog has fixed-width buttons; keep the full operation name on the review page.
    if (model.prompt === "flash") return t(installReview && model.reinstall ? "confirmReinstall"
      : installReview && model.upgrade ? "confirmUpdate" : "confirmErase")
    return t(({replaceBrowser:"confirmReplace", remember:"confirmRemember", restart:"restartNow", forgetWifi:"confirmErase"})[model.prompt] || "confirmRevoke")
  }
  Timer {
    interval: 3000
    running: root.visible && root.model.opened && root.dashboard && root.model.online && !root.live.pairing
    triggeredOnStart: root.live.stateData.webRequest !== undefined
    repeat: true
    onTriggered: root.live.pump(true)
  }
  Connections {
    target: root.live
    function onLockedChanged() {
      if (root.live.locked && root.section === "workspaceSettings") root.section = "controls"
    }
    function onCanSetPreviewChanged() {
      if (!root.live.canSetPreview && root.model.prompt === "webPreview") root.model.prompt = ""
    }
    function onCanSetSessionPreviewChanged() {
      if (!root.live.canSetSessionPreview && root.model.prompt === "sessionPreview") root.model.prompt = ""
    }
  }
  Connections {
    target: root.model
    function onOpenedChanged() {
      if (!root.model.opened) { root.section = "controls"; root.cursor = null }
    }
    function onSharingChanged() { root.cursor = null }
    function onRecoveryReadyChanged() { if (!root.dashboard) root.cursor = null }
    function onOnlineChanged() {
      if (root.model.online && root.reconnecting) root.model.prompt = ""
    }
    function onPairedChanged() { if (!root.updates) { root.cursor = null; root.section = "controls" } }
  }

  // Keep the keyboard order identical to the visible controls, including
  // dynamic adapter rows. Never carry focus into a confirmation page.
  function controls(parent, result) {
    for (const child of parent.children) {
      if (!child.visible || !child.enabled) continue
      if (child.navigationTarget) result.push(child)
      else controls(child, result)
    }
    return result
  }
  function moveCursor(dx, dy) {
    if (confirming || dropdownOpen) return
    const items = controls(root, [])
    if (!items.length) return
    const index = items.indexOf(cursor)
    if (index < 0) {
      // The first key reveals a cursor. In particular it must not write brightness.
      cursor = items[0]
    } else if (dx && cursor === remote.brightnessControl) {
      remote.adjustBrightness(dx)
    } else if (dx) {
      const next = items[index + dx]
      if (cursor.parent.navigationRow && next?.parent === cursor.parent) cursor = next
    } else if (dy) {
      let next = index + dy
      if (cursor.parent.navigationRow) {
        while (items[next]?.parent === cursor.parent) next += dy
      }
      const item = items[next]
      if (!item) return
      if (item.parent.navigationRow) {
        const row = items.filter(other => other.parent === item.parent)
        cursor = row.find(other => other.selected) || row[0]
      } else cursor = item
    }
    reveal(cursor)
  }
  function activate() {
    if (!editing && !confirming && cursor !== remote.brightnessControl && controls(root, []).includes(cursor)) cursor.clicked()
  }
  readonly property string page: updates ? "updates" : model.page
  readonly property bool dashboard: model.dashboard
  readonly property bool reviewing: model.reviewing
  readonly property bool installReview: page === "reviewInstall"
  readonly property bool completed: page === "installed" || page === "restored"
  readonly property bool errorPage: page === "failed" || page === "error"
  readonly property bool working: model.programming || ["search", "check", "preparing", "rehearsing", "testing"].includes(page)
  readonly property int stage: ["search", "empty", "device", "check"].includes(page) ? 0
    : ["verified", "preparing", "rehearsing"].includes(page) ? 1 : page === "ready" ? 2 : -1
  readonly property string missingRecovery: page === "verified" && model.custom && !model.recoveryReady
    ? model.device : ["device", "empty"].includes(page) ? model.markers.find(id => !model.readyMarkers.includes(id)) || "" : ""
  readonly property bool managing: !dashboard && !entering && !!model.savedId && ["device", "empty", "verified"].includes(page)
  readonly property int rowInset: Style.space(6)
  readonly property color ink: Commons.Color.popups.text
  readonly property color accent: Commons.Color.accent
  readonly property color danger: Commons.Color.urgent
  readonly property color secondary: Util.mix(Commons.Color.popups.background, ink, 0.78)
  spacing: Style.space(14)

  function t(key) { return strings.t(key) }
  readonly property string originalName: Protocol.firmwareName(model.recoveryVersion, true)
  function reviewWarning() {
    if (!installReview) return t(model.resume ? "resume.body" : "review.body").arg(originalName)
    if (model.reinstall) return t("reinstall.body")
    if (model.keepSettings) return t("upgrade.saved")
    return t(model.upgrade ? "upgrade.body" : "reviewInstall.body")
  }
  function recoveryHelp(id, key) {
    return key ? t("copyRecovery").arg(id.slice(-8)).arg(Protocol.recoveryVersion(key, id)).arg(model.recoveryFolder)
      : t("missingRecord").arg(id.slice(-8))
  }
  function explanation() {
    if (reviewing) return reviewWarning()
    if (errorPage || model.failure) {
      const code = model.failure
      if (["unsupported_board", "unsupported_flash", "unknown_firmware"].includes(code)) return t("error.unsupported")
      if (code.includes("package")) return model.stock
        ? t("error.package").arg(model.recoveryFolder) : recoveryHelp(model.device, model.recoveryKey)
      if (code === "recovery_exists_invalid") return t("error.recovery_exists_invalid").arg(model.recoveryVersion).arg(model.recoveryFolder)
      if (["stock_assets_unavailable", "recovery_write_failed", "unsafe_recovery_state"].includes(code))
        return t("error." + code).arg(model.recoveryFolder)
      return strings.t("error." + code, t(dashboard ? "error.body" : page + ".body"))
    }
    if (dashboard) {
      if (model.sharing) return t("wifiShare")
      if (model.syncBusy) return t("keepConnected")
      if (model.needsUpgrade) return t("legacyHint")
      if (!model.port && model.ports.length) return t("selectSync")
      return model.port ? t("syncHint") : t("offline")
    }
    if (page === "verified" && !model.writable) return t("readOnly.body")
    if (missingRecovery) return recoveryHelp(missingRecovery, model.recoveryByDevice[missingRecovery])
    if (page === "verified" && !model.recoveryReady) return t("prepare.body")
    if (page === "verified" && model.upgrade) return t("legacyVerified")
    if (page === "verified" && model.custom) return t(model.synced ? "custom.body" : "unsynced")
    if (page === "installed" && !model.synced) return t("unsynced")
    if (page === "restoring" && model.recoveryVersion) return t("restoringVersion").arg(originalName)
    if (page === "ready" && (model.custom || !model.canInstall)) return t("ready.recovery")
    if (page === "check" && model.retrying) return t("retry")
    if (page === "empty" && managing) return t("firmwareCable")
    if (page === "device" && !model.port) return t("select")
    if (page === "device" && model.pending.length) return t("pending")
    if (page === "device" && model.savedId) return t("manage.body")
    return t(page + ".body")
  }

  Ui.PanelHero {
    title: "OmaVibeTV"
    foreground: root.ink
    meta: {
      if (root.model.operation === "authorize") return root.t("authorizing")
      if (root.model.operation === "challenge") return root.t("requesting")
      if (root.updates || (root.dashboard && root.section !== "controls")) return root.t(root.section)
      if (root.model.prompt === "address") return root.t("find")
      if (root.model.operation === "pair") return root.t("pairBusy")
      if (root.model.operation === "forget-wifi") return root.t("forgetBusy")
      if (root.model.prompt === "pair") return root.t("pairWifi")
      if (root.model.foundId && !root.model.paired && !root.model.syncBusy && (root.dashboard || root.model.canPair))
        return root.t(root.model.needsUpgrade ? "updateAvailable" : "found")
      if (!root.dashboard) return root.t(root.model.savedId ? "manage" : "setup")
      if (root.model.operation === "wifi") return root.t("wifiBusy")
      if (root.model.sharing) return root.t("wifiConnect")
      // Consent is appended below the controls so it cannot move a button
      // under the pointer. Signal it here when the panel may need scrolling.
      if (root.home && root.scrollable && root.model.online && root.live.webRequest) return root.t("requestBelow")
      if (root.home && root.model.online && !root.live.power && !root.live.pairing) return root.t("screenOff")
      if (root.model.paired) return root.t(root.model.online ? "connected" : root.live.wifiPaused ? "wifiPaused" : "wifiLost")
      if (root.model.syncBusy) return root.t(root.model.retrying ? "usbRetry" : "syncActive")
      if (!root.model.port) return root.t(root.model.ports.length ? "choosePort" : "disconnected")
      if (root.model.synced && root.model.lastSync?.brightness === root.model.level) return root.t("synced")
      return root.t("usbReady")
    }
    iconComponent: Component {
      Controls.Label { host: root; text: "󰟴"; font.pixelSize: Style.font.display }
    }
    trailingControl: Component {
      RowLayout {
        readonly property bool navigationRow: true
        visible: root.nested || (root.dashboard && root.model.paired)
        spacing: Style.space(8)
        Controls.IconAction {
          host: root
          id: action
          iconText: root.nested ? "󰅖" : "󰒓"
          Accessible.name: root.t(root.nested ? "return" : "settings")
          enabled: !root.model.syncBusy && !root.working
          onClicked: {
            if (root.nested) root.back()
            else {
              root.settingsButton = action
              workspaceEditor.target = root.displayed.target
              root.section = "settings"
            }
          }
        }
        Ui.ToggleSwitch {
          id: powerSwitch
          readonly property bool navigationTarget: true
          visible: root.home && root.model.online && !root.live.pairing
          checked: root.live.power
          foreground: root.ink
          hasCursor: root.cursor === powerSwitch
          Accessible.role: Accessible.CheckBox
          Accessible.name: root.t("screenPower")
          Accessible.checkable: true
          Accessible.checked: checked
          Accessible.onPressAction: clicked()
          function clicked() { if (visible && enabled && !root.confirming) root.live.togglePower() }
          onHovered: hovered => { if (hovered) root.hover(powerSwitch) }
          onToggled: clicked()
        }
      }
    }
  }

  Ui.PanelSeparator { visible: !root.home || dashboardBody.implicitHeight > 0; foreground: root.ink }

  Controls.RowAction {
    host: root
    id: updateLink
    visible: root.showUpdateNotice
    iconText: "󰚰"
    text: root.t(root.live.updateNotice || "updates")
    onClicked: root.openUpdates()
  }

  UpdatesPage { id: updatesPage; panel: root }
  DeviceStatus { panel: root }
  Column {
    id: dashboardBody
    width: parent.width
    visible: root.dashboard && !root.entering && !root.updates
    spacing: Style.space(14)

    Controls.RowHint {
      host: root
      visible: !!root.model.failure || !!root.live.notice || root.model.prompt === "forgotten"
      text: root.model.failure ? root.explanation() : root.t(root.live.notice || "forgotten")
      color: root.model.failure || root.live.notice === "settingRejected" || root.live.notice === "error.settings_save_failed" ? root.danger : root.secondary
    }
    Controls.RowHint {
      host: root
      visible: root.home && root.model.paired && root.live.storage.failure === "secret_save_failed"
      text: root.t("error.secret_save_failed")
      color: root.danger
    }
    Controls.RowHint {
      host: root
      visible: root.model.online && root.live.stateData.saveFailed === true
      text: root.t("saveFailed")
      color: root.danger
    }
    Column {
      width: parent.width
      visible: root.home && !root.model.paired && root.model.recoverable.length > 1
      spacing: Style.space(5)
      Repeater {
        model: root.dashboard && root.model.recoverable.length > 1 ? root.model.recoverable : []
        delegate: Controls.Action {
          host: root
          required property string modelData
          selected: modelData === root.model.savedId
          text: root.t("savedDisplay").arg(modelData.slice(-8))
          enabled: !root.model.syncBusy
          onClicked: root.model.choose(modelData, root.model.port)
        }
      }
    }

    Controls.RowHint {
      host: root
      visible: root.model.online && root.home && ((root.live.locked && root.live.power) || root.live.pairing > 0)
      text: root.t(root.live.locked ? "screenLocked"
        : root.live.desktopInvitation ? "desktopInvitation" : "browserInvitation")
    }
    DisplayControls { id: remote; panel: root }

    // A changed label destroys the old buttons, including any press or
    // keyboard selection. A late click must never approve a new request.
    Repeater {
      model: root.model.opened && root.model.online && (root.home || root.section === "remote") && root.live.webRequest ? [root.live.webRequest] : []
      delegate: Column {
        id: request
        required property int modelData
        width: root.width
        spacing: Style.space(4)
        Controls.Label {
          host: root
          x: root.rowInset
          width: parent.width - 2 * x
          text: root.t("browserRequest").arg(String(request.modelData))
          color: root.accent
          font.pixelSize: Style.font.subtitle
          font.bold: true
        }
        Controls.RowHint { host: root; text: root.t("checkRequest"); color: root.ink }
        Controls.RowHint { host: root; text: root.t("requestScope") }
        Row {
          readonly property bool navigationRow: true
          width: parent.width
          spacing: Style.space(8)
          Repeater {
            model: [false, true]
            delegate: Controls.Action {
              host: root
              required property bool modelData
              width: (parent.width - parent.spacing) / 2
              cursorOnHover: false
              text: root.t(modelData ? "allowSession" : "declineSession")
              bordered: modelData
              onClicked: if (visible && !root.confirming) root.live.control({op: "webSession", request: request.modelData, allow: modelData})
            }
          }
        }
      }
    }

    SettingsPage {
      id: settingsPage
      panel: root
      onEditWorkspaces: {
        root.section = "workspaceSettings"
        root.cursor = workspaceEditor.selection()
      }
    }
    WorkspaceSettings { id: workspaceEditor; panel: root }
    Controls.RowHint {
      host: root
      visible: root.home && root.model.paired && !root.model.online
      text: root.t(root.live.wifiPaused ? "wifiResume" : "retryLive")
    }
    Controls.Action {
      host: root
      visible: root.home && root.model.paired && !root.model.online && !root.live.suspended
      bordered: true
      text: root.t("retryConnection")
      onClicked: root.live.refresh()
    }
    Controls.Action {
      host: root
      visible: root.home && root.model.paired && !root.model.online && !root.live.suspended
      text: root.t("enterAddress")
      onClicked: { root.model.failure = ""; root.model.prompt = "address" }
    }

    WebRemote { panel: root }
    Column {
      width: parent.width
      visible: root.home && !root.model.paired
      spacing: Style.space(8)
      Controls.RowHint {
        host: root
        visible: !root.model.failure && (!root.model.lockedNode || root.model.needsUpgrade) && (!root.model.foundId || root.model.needsUpgrade || root.model.sharing || root.model.syncBusy)
        text: root.dashboard ? root.explanation() : ""
      }
      Row {
        width: parent.width
        readonly property bool navigationRow: true
        visible: !!root.model.port && !root.model.lockedNode && !root.model.sharing && !root.model.foundId && !root.model.needsUpgrade
        spacing: Style.space(6)
        Controls.Action {
          host: root
          width: (parent.width - parent.spacing) / 2
          text: root.t("wifiConnect")
          bordered: true
          enabled: !root.model.syncBusy
          onClicked: { root.model.prompt = ""; root.model.failure = ""; root.model.sharing = true }
        }
        Controls.Action {
          host: root
          width: (parent.width - parent.spacing) / 2
          text: root.t("sync")
          enabled: !root.model.syncBusy
          onClicked: root.model.sync()
        }
      }
      Controls.PairRemember { host: root; id: rememberUsb; visible: root.model.sharing }
      Controls.Action {
        host: root
        visible: root.model.sharing
        text: root.t("wifiConfirm")
        bordered: true
        enabled: !root.model.syncBusy && !!root.model.port
        onClicked: root.model.pair(rememberUsb.visible && rememberUsb.checked)
      }
      Controls.Action {
        host: root
        visible: root.model.sharing
        text: root.t("cancel")
        onClicked: root.model.sharing = false
      }
    }
  }

  Pairing { id: pairing; panel: root }

  Controls.RowAction {
    host: root
    id: usbMaintenance
    visible: root.home && !root.model.paired && !root.model.sharing && root.model.ports.length > 0
    enabled: !root.model.syncBusy
    text: root.t("manage")
    iconText: "󰒓"
    onClicked: root.model.maintain()
  }

  MaintenanceActions { id: maintenanceActions; panel: root }
}
