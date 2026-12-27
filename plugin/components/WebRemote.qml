import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui

Column {
  required property Item panel
  width: parent.width
  visible: panel.section === "remote"
  spacing: Style.space(10)
  Controls.RowHint { host: panel; text: panel.t(panel.model.online ? "webPurpose" : "retryLive") }
  Controls.Detail { host: panel; visible: panel.model.online; label: panel.t("remote"); value: "http://omavibetv.local/" }
  Controls.Detail { host: panel; visible: panel.model.online; label: panel.t("manualAddress"); value: "http://" + panel.live.ip + "/" }
  Ui.PanelSeparator { visible: sessionGroup.visible; foreground: panel.ink }
  Column {
    id: sessionGroup
    width: parent.width
    spacing: Style.space(4)
    visible: panel.model.online && panel.live.stateData.webSession !== undefined && !panel.live.webRequest && (!panel.live.pairing || panel.live.webSession)
    Ui.PanelSectionHeader { text: panel.t("temporarySession"); foreground: panel.ink }
    Controls.RowHint { host: panel; text: panel.t(panel.live.webSession ? "sessionActive" : "sessionHint") }
    Controls.SwitchRow {
      host: panel
      visible: panel.live.canSetSessionPreview
      label: panel.t("sessionPreview")
      description: panel.t("sessionPreviewHint")
      checked: panel.live.sessionPreview
      onClicked: {
        if (checked) panel.live.control({op: "webPreview", client: "session", enabled: false})
        else panel.model.prompt = "sessionPreview"
      }
    }
    Controls.RowAction {
      host: panel
      visible: panel.live.webSession
      text: panel.t("endSession")
      onClicked: panel.live.control({op: "revoke", client: "session"})
    }
  }
  Ui.PanelSeparator { visible: browserHeading.visible; foreground: panel.ink }
  Ui.PanelSectionHeader {
    id: browserHeading
    visible: panel.model.online && panel.live.stateData.webSession !== undefined && (!panel.live.webRequest || panel.live.phone)
    text: panel.t("browserPairing")
    foreground: panel.ink
  }
  Controls.RowHint {
    host: panel
    visible: panel.model.online && !panel.live.webRequest
    text: panel.t(panel.live.desktopInvitation ? "desktopInvitation" : panel.live.pairing
      ? (panel.live.browserCode ? "enterBrowserCode" : "remoteHint") : panel.live.phone ? "browserLinked" : "webHint")
  }
  Controls.Label {
    host: panel
    width: parent.width
    horizontalAlignment: Text.AlignHCenter
    font.pixelSize: Style.space(36)
    font.letterSpacing: Style.space(5)
    color: panel.accent
    visible: !!text
    text: panel.model.opened && parent.visible && panel.live.pairing && !panel.live.desktopInvitation ? panel.live.browserCode : ""
  }
  Controls.Action {
    host: panel
    visible: panel.model.online && !panel.live.desktopInvitation && !panel.live.webRequest
    bordered: true
    text: panel.live.pairing ? panel.t("cancelPair").arg(Commons.I18n.formatNumber(panel.live.pairing))
      : panel.t(panel.live.phone ? "replaceBrowser" : "pairPhone")
    onClicked: {
      if (panel.live.phone && !panel.live.pairing) panel.model.prompt = "replaceBrowser"
      else panel.live.control({op: "allow", client: panel.live.pairing ? "cancel" : "phone"})
    }
  }
  Controls.SwitchRow {
    host: panel
    visible: panel.live.canSetPreview
    label: panel.t("webPreview")
    description: panel.t("webPreviewHint")
    checked: panel.live.webPreview
    onClicked: {
      if (checked) panel.live.control({op: "webPreview", enabled: false})
      else panel.model.prompt = "webPreview"
    }
  }
  Controls.RowAction {
    host: panel
    foreground: panel.danger
    visible: panel.model.online && panel.live.phone && !panel.live.pairing
    text: panel.t("revokePhone")
    onClicked: panel.model.prompt = "phone"
  }
}
