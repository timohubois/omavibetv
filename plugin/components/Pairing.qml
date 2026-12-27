import QtQuick
import qs.Commons
import "../Protocol.js" as Protocol

Column {
  required property Item panel
  readonly property bool editing: (code.visible && code.activeFocus) || (address.visible && address.activeFocus)
  Connections {
    target: panel.model
    function onPromptChanged() {
      if (panel.entering || panel.cursor === code || panel.cursor === address) panel.cursor = null
      code.clear()
      address.clear()
      if (code.activeFocus || address.activeFocus) panel.editingFinished()
      if (panel.entering) Qt.callLater(() => {
        if (panel.model.prompt === "pair") code.forceActiveFocus()
        else if (panel.model.prompt === "address") address.forceActiveFocus()
      })
    }
  }

  width: parent.width
  spacing: Style.space(8)
  visible: !panel.updates && (panel.reconnecting || ((panel.model.canPair || panel.model.operation === "pair" || panel.model.operation === "challenge") && !panel.model.sharing))
  Controls.RowHint {
    host: panel
    visible: !!panel.model.failure && (!panel.dashboard || panel.entering)
    text: visible ? panel.explanation() : ""
    color: panel.danger
  }
  Controls.RowHint {
    host: panel
    visible: !panel.entering && !panel.model.failure && !!panel.model.foundId && (!panel.model.needsUpgrade || !panel.dashboard)
    text: panel.t(panel.model.needsUpgrade ? "legacyHint" : panel.model.pairingBlocked ? "error.pairing_busy" : "connectHint")
  }
  Controls.RowHint {
    host: panel
    visible: !panel.entering && !!panel.live.storage.failure && panel.live.storage.saved
    text: panel.t("error." + panel.live.storage.failure)
  }
  Controls.Action {
    host: panel
    visible: !panel.entering && panel.live.storage.saved
    enabled: !panel.live.storage.operation
    text: panel.live.storage.unreadable ? panel.t("forgetUnreadable") : panel.t("forgetToken").arg(panel.live.storage.device.slice(-8))
    onClicked: panel.live.storage.forget()
  }
  Controls.Action {
    host: panel
    visible: !panel.entering && panel.model.connectable
    text: panel.t("connect")
    bordered: true
    onClicked: panel.model.connectDisplay()
  }
  Controls.Action {
    host: panel
    visible: !panel.entering && !panel.model.foundId && (!panel.model.verifiedUsb || panel.model.wifiSaved)
    text: panel.t("find")
    onClicked: { panel.model.failure = ""; panel.model.prompt = "address" }
  }
  Column {
    width: parent.width
    spacing: Style.space(8)
    visible: panel.entering
    enabled: !panel.model.syncBusy
    Controls.RowHint {
      host: panel
      text: panel.reconnecting ? panel.t("reconnectHint") : panel.model.prompt === "address" ? panel.t("connectHint")
        : panel.model.seconds ? panel.t("pairHint").arg(panel.model.seconds) : panel.t("expired")
    }
    Controls.RowHint {
      host: panel
      visible: panel.reconnecting && !!panel.live.notice
      text: visible ? panel.t(panel.live.notice) : ""
      color: panel.danger
    }
    Controls.Editor {
      host: panel
      id: address
      visible: panel.model.prompt === "address"
      placeholderText: panel.t(panel.reconnecting ? "privateIpHint" : "ipHint")
      maximumLength: 15
      onTextEdited: { panel.model.pairingBlocked = panel.model.updateRequired = false; panel.model.failure = "" }
      validator: RegularExpressionValidator { regularExpression: /[0-9.]{0,15}/ }
      onAccepted: if (requestCode.enabled) requestCode.clicked()
    }
    Controls.Action {
      host: panel
      id: requestCode
      visible: panel.reconnecting || (panel.model.prompt === "address" ? !panel.model.pairingBlocked && !panel.model.updateRequired : !panel.model.seconds && !panel.model.pairingBlocked)
      enabled: panel.reconnecting ? !panel.live.suspended && !panel.live.transmitting && Protocol.privateIp(address.text)
        : !address.text || Protocol.privateIp(address.text)
      text: panel.t(panel.reconnecting ? "reconnect" : "requestCode")
      bordered: true
      onClicked: {
        if (panel.reconnecting) panel.live.reconnect(address.text)
        else panel.model.connectDisplay(address.text)
      }
    }
    Controls.Editor {
      host: panel
      id: code
      visible: panel.model.prompt === "pair" && panel.model.seconds > 0
      password: true
      inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
      placeholderText: panel.t("code")
      maximumLength: 6
      validator: RegularExpressionValidator { regularExpression: /[0-9]{6}/ }
      onAccepted: if (link.enabled) link.clicked()
    }
    Controls.PairRemember { host: panel; id: rememberCode; visible: code.visible }
    Controls.Action {
      host: panel
      id: link
      text: panel.t("connect")
      bordered: true
      visible: code.visible && code.acceptableInput
      enabled: visible
      onClicked: {
        panel.model.pairCode(code.text, rememberCode.visible && rememberCode.checked)
        if (panel.model.operation !== "pair") return
        code.clear()
        panel.editingFinished()
      }
    }
    Controls.Action { host: panel; text: panel.t("cancel"); onClicked: panel.back() }
  }
}
