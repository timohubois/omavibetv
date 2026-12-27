import QtQuick
import qs.Commons
import qs.Ui as Ui

Column {
  required property Item panel
  readonly property bool editing: otaCode.visible && otaCode.activeFocus
  function confirm() { panel.model.confirmOta(otaCode.text) }

  width: parent.width
  visible: panel.updates
  spacing: Style.space(6)
  Ui.PanelSectionHeader { text: panel.t("plugin.title"); foreground: panel.ink }
  Controls.RowHint {
    host: panel
    text: panel.t("plugin." + panel.live.pluginUpdates.state)
    color: panel.live.pluginUpdates.state === "failed" ? panel.danger : panel.secondary
  }
  Controls.RowAction {
    host: panel
    visible: !["offlineInstall", "restart"].includes(panel.live.pluginUpdates.state)
    enabled: !panel.live.pluginUpdates.blocked && !panel.live.pluginUpdates.busy
    iconText: "󰑐"
    text: panel.t("plugin.check")
    onClicked: panel.model.checkPlugin()
  }
  Controls.RowAction {
    host: panel
    visible: panel.live.pluginUpdates.available
    enabled: !panel.live.pluginUpdates.blocked
    iconText: "󰚰"
    text: panel.t("plugin.review")
    onClicked: panel.model.prompt = "pluginUpdate"
  }
  Controls.SwitchRow {
    host: panel
    visible: !["offlineInstall", "restart"].includes(panel.live.pluginUpdates.state)
    label: panel.t("plugin.autoCheck")
    description: panel.t("plugin.autoHint")
    checked: panel.live.autoChecks
    enabled: panel.live.canSetAutoChecks
    onClicked: panel.live.setAutoChecks(!checked)
  }
  Controls.RowHint {
    host: panel
    visible: panel.live.autoChecksFailed
    color: panel.danger
    text: panel.t("error.local_state")
  }

  Ui.PanelSeparator { foreground: panel.ink }
  Ui.PanelSectionHeader { text: panel.t("firmwareHeading"); foreground: panel.ink }
  Controls.RowHint {
    host: panel
    visible: !panel.live.otaBusy && !panel.model.otaCodeReady
    text: panel.t(!panel.model.online ? "ota.connect" : panel.live.firmwareUpdate === "available" && !panel.live.power
      ? "ota.power" : "ota." + (panel.live.firmwareUpdate || "unknown"))
  }
  Controls.RowHint {
    host: panel
    visible: panel.live.otaBusy
    text: panel.t(panel.live.otaUpdating ? "ota.progressHint" : "ota.requesting")
  }
  Controls.RowHint {
    host: panel
    visible: !!panel.live.otaNotice
    color: panel.live.otaNotice === "ota.done" ? panel.secondary : panel.danger
    text: panel.live.otaNotice ? panel.t(panel.live.otaNotice) : ""
  }
  Controls.RowAction {
    host: panel
    visible: panel.model.online && panel.live.firmwareUpdate === "usb"
    enabled: !panel.model.hardwareBlocked
    iconText: "󰕓"
    text: panel.t("manage")
    onClicked: { panel.section = "settings"; panel.model.maintain() }
  }
  Controls.RowAction {
    host: panel
    visible: panel.model.online && panel.live.firmwareUpdate === "available" && !panel.live.otaBusy && !panel.live.otaCodeOwner
    enabled: panel.model.canRequestOta
    iconText: "󰖩"
    text: panel.t("ota.request")
    onClicked: panel.model.requestOta()
  }
  Controls.RowHint { host: panel; visible: panel.model.otaCodeReady; text: panel.t("ota.codeHint") }
  Controls.Editor {
    host: panel
    id: otaCode
    visible: panel.model.otaCodeReady
    password: true
    font.letterSpacing: text.length ? Math.round(Style.font.body * 0.25) : 0
    inputMethodHints: Qt.ImhLatinOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
    placeholderText: panel.t("ota.code")
    maximumLength: 39
    validator: RegularExpressionValidator { regularExpression: /[0-9A-Za-z -]{0,39}/ }
    onAccepted: if (reviewOta.enabled && reviewOta.visible) reviewOta.clicked()
    onVisibleChanged: {
      if (visible) Qt.callLater(() => { if (visible && !panel.confirming) forceActiveFocus() })
      else {
        clear()
        if (panel.cursor === otaCode) panel.cursor = null
        if (activeFocus) panel.editingFinished()
      }
    }
  }
  Controls.RowAction {
    host: panel
    id: reviewOta
    visible: panel.model.otaCodeReady
    enabled: visible && panel.live.validOtaCode(otaCode.text)
    bordered: true
    text: panel.t("ota.review")
    onClicked: panel.model.prompt = "otaUpdate"
  }
  Controls.RowAction {
    host: panel
    visible: panel.model.otaCodeReady
    text: panel.t("cancel")
    onClicked: panel.model.cancelOta()
  }
}
