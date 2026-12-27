import QtQuick
import qs.Commons
import qs.Ui as Ui
import "../Themes.js" as Themes

Column {
  required property Item panel
  id: settingsPage
  width: parent.width
  visible: panel.settings
  spacing: panel.spacing
  readonly property alias themeMenu: themePicker
  readonly property alias updatesLink: settingsUpdates
  readonly property alias remoteLink: settingsRemote
  readonly property alias maintenanceLink: maintenance
  readonly property alias workspacesLink: configure
  readonly property string displayTheme: Themes.themeFor(panel.live.stateData.colors) || panel.t("customTheme")
  signal editWorkspaces()

  Controls.RowAction {
    host: panel
    id: configure
    visible: panel.model.online && panel.live.hasViewPrefs && !panel.live.locked && !panel.live.pairing
    text: panel.t("workspaceSettings")
    iconText: "󰕮"
    onClicked: settingsPage.editWorkspaces()
  }
  Ui.PanelSeparator { visible: configure.visible; foreground: panel.ink }

  Column {
    width: parent.width
    visible: panel.model.online
    spacing: Style.space(4)
    Ui.PanelSectionHeader { text: panel.t("followOmarchy"); foreground: panel.ink }
    Controls.SwitchRow {
      host: panel
      label: panel.t("followTheme")
      checked: panel.live.follow
      description: checked ? panel.t("followValue").arg(settingsPage.displayTheme) : panel.t("followCustom")
      onClicked: panel.live.control({op: "preferences", follow: !checked})
    }
    Controls.Picker {
      host: panel
      id: themePicker
      visible: !panel.live.follow
      x: panel.rowInset
      width: panel.width - 2 * x
      options: Object.keys(Themes.palettes)
      Binding on value {
        when: !themePicker.popupOpen
        restoreMode: Binding.RestoreNone
        value: settingsPage.displayTheme
      }
      onChanged: name => panel.live.control({op: "preferences", follow: false, colors: Themes.palettes[name].slice(0, panel.live.stateData.colors?.length)})
    }
    Controls.SwitchRow {
      host: panel
      label: panel.t("followFont")
      checked: panel.live.fontOverride === -1
      readonly property string fontName: ["JetBrains Mono", "Adwaita Mono", "Desk Mono"][panel.live.stateData.font] || ""
      description: !checked ? panel.t("followCustom") : fontName ? panel.t("followValue").arg(fontName) : panel.t("followDefault")
      enabled: panel.live.stateData.font !== undefined
      onClicked: panel.live.control({op: "preferences", fontOverride: checked ? panel.live.stateData.font : -1})
    }
    Controls.Options {
      host: panel
      visible: panel.live.fontOverride !== -1
      values: [0, 1, 2]
      labels: ["JetBrains", "Adwaita", "Desk Mono"]
      current: panel.live.fontOverride
      onChosen: value => panel.live.control({op: "preferences", fontOverride: value})
    }
    Controls.SwitchRow {
      host: panel
      label: panel.t("followClock")
      checked: panel.live.clock === 0
      description: !checked ? panel.t("followCustom") : panel.live.stateData.hour12 === undefined ? panel.t("followDefault")
        : panel.t("followValue").arg(panel.t(panel.live.stateData.hour12 ? "hour12" : "hour24"))
      enabled: panel.live.stateData.hour12 !== undefined
      onClicked: panel.live.control({op: "preferences", clock: checked ? (panel.live.stateData.hour12 ? 12 : 24) : 0})
    }
    Controls.Options {
      host: panel
      visible: panel.live.clock !== 0
      values: [12, 24]
      labels: [panel.t("hour12"), panel.t("hour24")]
      current: panel.live.clock
      onChosen: value => panel.live.control({op: "preferences", clock: value})
    }
    Controls.SwitchRow {
      host: panel
      visible: panel.live.supportsLock
      label: panel.t("lockFollow")
      description: panel.t(checked ? "lockHint" : "lockIgnored")
      checked: panel.live.lockFollow
      onClicked: panel.live.control({op: "preferences", lockFollow: !checked})
    }
  }
  Ui.PanelSeparator { visible: panel.model.online; foreground: panel.ink }
  Column {
    width: parent.width
    spacing: Style.space(4)
    Ui.PanelSectionHeader { text: panel.t("sharing"); foreground: panel.ink }
    Repeater {
      model: panel.live.sources
      delegate: Controls.SwitchRow {
        host: panel
        required property string modelData
        label: panel.t("share." + modelData)
        description: panel.t("shareSummary." + modelData)
        checked: panel.live.shared.includes(modelData)
        enabled: panel.model.online || checked
        onClicked: {
          if (checked) panel.live.share(modelData, false)
          else panel.model.prompt = modelData
        }
      }
    }
    Controls.RowHint {
      host: panel
      visible: panel.pendingSources.length > 0
      text: panel.t("unavailable").arg(panel.pendingSources.map(s => panel.t("share." + s)).join(", "))
    }
    Controls.RowHint { host: panel; visible: panel.live.invalidWeatherCity; text: panel.t("weatherCityInvalid") }

  }
  Ui.PanelSeparator { foreground: panel.ink }
  Column {
    width: parent.width
    spacing: Style.space(4)
    Ui.PanelSectionHeader { text: panel.t("connection"); foreground: panel.ink }
    Controls.SwitchRow {
      host: panel
      label: panel.t("wifi")
      checked: panel.model.online
      description: panel.model.operation === "wifi-on" ? panel.t("wifiStarting")
        : checked ? panel.live.wifiName || panel.t(panel.live.wifiSupported ? "connected" : "wifiLegacy")
        : panel.t(!panel.model.paired ? "wifiUnpaired" : panel.model.canWakeWifi ? "wifiResumeUsb" : "wifiResume")
      enabled: !!panel.model.wifiTarget && (checked || !panel.model.operation)
      onClicked: if (enabled) panel.model.prompt = checked ? "wifiOff" : "wifiOn"
    }
    Controls.RowAction {
      host: panel
      visible: panel.model.online && panel.live.wifiSupported
      enabled: !!panel.model.wifiTarget
      text: panel.t("forgetNetwork")
      iconText: "󰖪"
      onClicked: if (enabled) panel.model.prompt = "forgetNetwork"
    }
    Controls.SwitchRow {
      host: panel
      // A saved connection for another TV is not this TV's preference.
      readonly property bool other: panel.live.storage.saved && panel.live.storage.device !== panel.live.device
      label: panel.t("remember")
      checked: !!panel.live.storage.device && !other
      enabled: !panel.live.storage.operation && !other && (checked || (panel.model.online && panel.live.storage.available))
      opacity: enabled ? 1 : 0.78
      description: other && !panel.live.storage.unreadable ? panel.t("otherDisplay")
        : panel.live.storage.failure || panel.live.storage.unreadable ? panel.t("rememberWhat")
        : panel.live.storage.operation === "vault-status" ? panel.t("checkingStorage")
        : !checked && !panel.live.storage.available ? panel.t("sessionOnly")
        : !checked && !panel.model.online ? panel.t("rememberNeedsConnection") : panel.t("rememberWhat")
      onClicked: {
        if (!enabled) return
        if (checked) panel.live.storage.forget()
        else panel.model.prompt = "remember"
      }
    }
    Controls.RowHint {
      host: panel
      visible: !!panel.live.storage.failure || panel.live.stateError
      text: panel.t("error." + (panel.live.storage.failure || "local_state"))
      color: panel.danger
    }
    Controls.RowAction {
      host: panel
      iconText: "󰌋"
      visible: panel.live.storage.saved && panel.live.storage.device !== panel.live.device
      enabled: !panel.live.storage.operation
      text: panel.live.storage.unreadable ? panel.t("forgetUnreadable") : panel.t("forgetToken").arg(panel.live.storage.device.slice(-8))
      onClicked: panel.live.storage.forget()
    }
    Controls.RowAction {
      host: panel
      id: settingsRemote
      visible: panel.model.online
      text: panel.t("remote")
      iconText: "󰖟"
      onClicked: panel.section = "remote"
    }
    Controls.RowAction {
      host: panel
      id: settingsUpdates
      text: panel.t("updates")
      iconText: "󰚰"
      onClicked: panel.openUpdates()
    }
    Ui.PanelSeparator { visible: maintenance.visible; foreground: panel.ink }
    Controls.RowAction {
      host: panel
      id: maintenance
      visible: panel.model.online || panel.model.ports.length > 0
      text: panel.t("manage")
      iconText: "󰒓"
      onClicked: panel.model.maintain()
    }
  }
}
