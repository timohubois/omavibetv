import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui
import "../Protocol.js" as Protocol

Column {
  required property Item panel
  width: parent.width
  spacing: panel.spacing

  Column {
    width: parent.width
    visible: panel.managing
    spacing: Style.space(4)
    Ui.PanelSectionHeader { text: panel.t("device"); foreground: panel.ink }
    Controls.Detail {
      host: panel
      label: panel.t(panel.model.custom ? "verifiedDisplay" : "savedDisplay").arg(panel.model.savedId.slice(-8))
      value: panel.model.paired ? (panel.model.online ? panel.live.ip : panel.t("wifiWaiting"))
        : panel.model.port || panel.t(panel.model.ports.length ? "choosePort" : "disconnected")
    }
    Controls.Detail {
      host: panel
      visible: !!value && !panel.model.custom
      label: panel.t(panel.model.online ? "version" : "lastFirmware")
      value: Protocol.firmwareName(panel.model.online ? panel.live.stateData.firmware : panel.model.lastSync?.firmware)
    }
    Controls.Detail {
      host: panel
      readonly property double timestamp: panel.model.paired ? panel.live.syncedAt : panel.model.lastSync?.time || 0
      visible: timestamp > 0
      label: panel.t("lastSync")
      value: timestamp ? new Date(timestamp).toLocaleString(Qt.locale(Commons.I18n.formatLocale), Locale.ShortFormat) : ""
    }
    Controls.RowAction {
      host: panel
      visible: panel.model.paired && panel.model.online
      iconText: "󰜉"
      text: panel.t("restart")
      onClicked: panel.model.prompt = "restart"
    }
    Ui.PanelSeparator { foreground: panel.ink }
  }

  Column {
    width: parent.width
    visible: !panel.updates && !panel.dashboard && !panel.entering && !(panel.model.foundId && !panel.model.savedId && !panel.model.pending.length && ["device", "empty"].includes(panel.page))
    spacing: Style.space(5)
    Controls.RowHint {
      host: panel
      visible: panel.managing && !!panel.live.notice
      text: panel.live.notice ? panel.t(panel.live.notice) : ""
      color: panel.danger
    }
    Ui.PanelSectionHeader { visible: panel.managing; text: panel.t("firmwareHeading"); foreground: panel.ink }
    Controls.Label {
      host: panel
      visible: !panel.managing || panel.page === "verified"
      x: panel.rowInset
      width: parent.width - 2 * x
      text: panel.installReview && panel.model.reinstall ? panel.t("reinstall.title")
        : panel.installReview && panel.model.upgrade ? panel.t("upgrade.title")
        : panel.page === "device" && panel.model.pending.length ? panel.t("pendingTitle")
        : panel.t((panel.reviewing && panel.model.resume ? "resume"
        : panel.page === "verified" && panel.model.custom ? "custom" : panel.page) + ".title")
      font.bold: true
      font.pixelSize: Style.font.subtitle
      color: panel.errorPage || panel.reviewing || (panel.page === "device" && panel.model.pending.length) ? panel.danger : panel.ink
    }
    Controls.RowHint { host: panel; text: panel.explanation() }
    Controls.RowHint { host: panel; visible: panel.page === "empty" && !panel.model.savedId; text: panel.t("setupHint") }
    Controls.Label {
      host: panel
      visible: panel.errorPage && panel.model.failure !== ""
      x: panel.rowInset
      width: parent.width - 2 * x
      font.pixelSize: Style.font.bodySmall
      color: panel.secondary
      text: panel.t("errorCode").arg(panel.model.failure)
    }
  }

  Column {
    width: parent.width
    visible: !panel.entering && (panel.page === "device" || (panel.home && !panel.model.paired)) && panel.model.ports.length > 1
    Repeater {
      model: panel.model.ports.length > 1 ? panel.model.ports : []
      delegate: Controls.Action {
        host: panel
        required property string modelData
        text: modelData
        iconText: "󰕓"
        enabled: !panel.model.syncBusy
        selected: panel.model.port === modelData
        onClicked: {
          if (panel.dashboard) panel.model.choose(panel.model.savedId, modelData)
          else panel.model.port = modelData
        }
      }
    }
  }
  Column {
    width: parent.width
    spacing: Style.space(4)
    visible: !panel.entering && !!panel.model.lockedNode
      && (panel.page === "device" || (panel.home && !panel.model.paired && !panel.model.foundId && !panel.model.needsUpgrade))
    Controls.RowHint {
      host: panel
      visible: !!panel.model.accessFailure
      color: panel.danger
      text: panel.strings.t("error." + panel.model.accessFailure, panel.t("error.usb_access_failed"))
    }
    Controls.Action {
      host: panel
      text: panel.t("usbAccess").arg(panel.model.port)
      bordered: true
      enabled: !panel.model.syncBusy
      onClicked: panel.model.prompt = "usbAccess"
    }
  }
}
