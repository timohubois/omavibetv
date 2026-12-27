import QtQuick
import QtQuick.Layouts
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui
import "../Protocol.js" as Protocol

Column {
  required property Item panel
  readonly property alias updatesLink: offlineUpdates
  width: parent.width
  spacing: panel.spacing

  Column {
    width: parent.width
    spacing: Style.space(5)
    visible: !panel.entering && (panel.completed || (panel.model.port !== "" && (panel.stage >= 0 || panel.reviewing)))
    Controls.Detail { host: panel; visible: !panel.completed; label: panel.t("port"); value: panel.model.port }
    Controls.Detail { host: panel; visible: !!panel.model.device; label: panel.t("identity"); value: panel.model.device.slice(-8) }
    Controls.Detail { host: panel; visible: panel.stage >= 1; label: panel.t("board"); value: "ESP8266 · SmallTV" }
    Controls.Detail { host: panel; visible: panel.stage >= 1; label: panel.t("display"); value: "ST7789 · 240 × 240" }
    Controls.Detail { host: panel; visible: panel.stage >= 1; label: panel.t("flash"); value: "4 MiB" }
    Controls.Detail {
      host: panel
      visible: !!value || panel.reviewing
      label: panel.t("firmware")
      value: Protocol.firmwareName(panel.model.firmware, panel.model.stock) || (panel.reviewing ? panel.t("unverified") : "")
    }
    Controls.Detail {
      host: panel
      visible: panel.reviewing
      label: panel.t(panel.installReview ? "installTo" : "restoreTo")
      value: panel.installReview ? Protocol.firmwareName(Protocol.omaVersion) : panel.originalName
    }
    Controls.Detail {
      host: panel
      visible: !!value && panel.model.custom && (panel.stage >= 1 || panel.installReview)
      label: panel.t("recovery")
      value: panel.originalName
    }
    Controls.Detail {
      host: panel
      visible: panel.stage >= 1 && panel.model.custom && panel.model.freeHeap > 0
      label: panel.t("heap")
      value: panel.t("bytes").arg(Commons.I18n.formatNumber(panel.model.freeHeap))
    }
  }

  Column {
    x: panel.rowInset
    width: parent.width - 2 * x
    visible: panel.working
    spacing: Style.space(6)
    id: progress
    readonly property var step: panel.model.step
    RowLayout {
      width: parent.width
      Controls.Label {
        host: panel
        Layout.fillWidth: true
        text: progress.step ? panel.t("phase." + progress.step.phase) : panel.t("waiting")
        font.pixelSize: Style.font.bodySmall
      }
      Controls.Label {
        host: panel
        visible: !!progress.step
        color: panel.accent
        text: progress.step ? panel.t("percent").arg(Commons.I18n.formatNumber(Math.floor(100 * progress.step.bytes / progress.step.total))) : ""
      }
    }
    Rectangle {
      visible: !!parent.step
      width: parent.width
      height: Style.space(4)
      color: Util.mix(Commons.Color.popups.background, panel.accent, 0.2)
      Rectangle {
        height: parent.height
        width: progress.step ? parent.width * progress.step.bytes / progress.step.total : 0
        color: panel.accent
      }
    }
  }

  Column {
    width: parent.width
    visible: !panel.updates && !panel.dashboard && !panel.entering
    spacing: Style.space(4)
    Controls.Action {
      host: panel
      visible: panel.page === "device" && !!panel.model.port && !panel.model.lockedNode
      bordered: true
      text: panel.t("check")
      iconText: "󰕥"
      onClicked: panel.model.check()
    }
    Controls.Action {
      host: panel
      visible: !!panel.missingRecovery
      text: panel.t("rescan")
      onClicked: panel.model.run(["scan"])
    }
    Repeater {
      model: panel.page === "device" && panel.model.port && !panel.model.lockedNode && panel.model.writable
        ? panel.model.readyMarkers : []
      delegate: Controls.Action {
        host: panel
        required property string modelData
        enabled: !!panel.model.port
        text: panel.t(panel.model.pending.includes(modelData) ? "resume" : "recover").arg(modelData.slice(-8))
        iconText: "󰦛"
        onClicked: panel.model.review(modelData)
      }
    }
    Controls.Action {
      host: panel
      visible: panel.page === "verified" && panel.model.writable && !panel.model.recoveryReady && panel.model.stock
      bordered: true
      iconText: "󰦛"
      text: panel.t("prepare")
      onClicked: panel.model.prepare()
    }
    Controls.Action {
      host: panel
      visible: panel.page === "verified" && panel.model.recoveryReady
      bordered: true
      iconText: "󰕥"
      text: panel.t("rehearse")
      onClicked: panel.model.rehearse()
    }
    Controls.Action {
      host: panel
      visible: panel.page === "ready" && panel.model.writable && panel.model.canInstall && panel.model.installSource
      bordered: true
      text: panel.t(panel.model.reinstall ? "reinstall" : panel.model.upgrade ? "upgrade" : "install")
      iconText: "󰕥"
      onClicked: panel.model.testInstall()
    }
    Controls.Action {
      host: panel
      visible: panel.page === "ready" && panel.model.writable
      text: panel.t("maintenance")
      iconText: "󰦛"
      bordered: true
      onClicked: panel.model.review("")
    }
    Controls.Action {
      host: panel
      visible: panel.reviewing
      Accessible.role: Accessible.CheckBox
      Accessible.checkable: true
      Accessible.checked: panel.model.acknowledged
      iconText: panel.model.acknowledged ? "󰄲" : "󰄱"
      text: panel.t(panel.installReview && panel.model.keepSettings ? "acknowledgeUpgrade" : "acknowledge")
      onClicked: panel.model.acknowledged = !panel.model.acknowledged
    }
    Controls.Action {
      host: panel
      visible: panel.reviewing
      enabled: panel.model.acknowledged
      foreground: panel.danger
      accent: panel.danger
      bordered: true
      text: panel.t(panel.installReview ? (panel.model.reinstall ? "confirmReinstall" : panel.model.upgrade ? "confirmUpgrade" : "confirmInstall") : "erase")
      onClicked: panel.model.prompt = "flash"
    }
    Controls.Action {
      host: panel
      visible: panel.reviewing || (panel.page === "ready" && !panel.model.savedId) || panel.completed || panel.errorPage
      text: panel.t(panel.reviewing ? "cancel" : panel.page === "error" ? "rescan" : "done")
      onClicked: {
        if (panel.reviewing) panel.model.cancelReview()
        else if (panel.page === "ready") panel.closeRequested()
        else panel.model.dismiss()
      }
    }
  }

  Ui.PanelSeparator { visible: resetGroup.visible; foreground: panel.ink }
  Controls.RowAction {
    host: panel
    id: offlineUpdates
    visible: panel.updateEntry && !panel.model.paired && !panel.showUpdateNotice
    iconText: "󰚰"
    text: panel.t("updates")
    onClicked: panel.openUpdates()
  }
  Column {
    id: resetGroup
    width: parent.width
    spacing: Style.space(4)
    visible: panel.managing && (canUnpair || canReset)
    readonly property bool canUnpair: panel.model.paired && panel.model.online
    readonly property bool canReset: !!panel.model.port && !panel.model.lockedNode && (panel.model.paired || (panel.model.verifiedUsb && panel.model.wifiSaved))
    Ui.PanelSectionHeader { text: panel.t("reset"); foreground: panel.ink }
    Controls.RowAction {
      host: panel
      visible: resetGroup.canUnpair
      enabled: !panel.live.storage.operation
      iconText: "󰌸"
      text: panel.t("unpair")
      onClicked: panel.model.prompt = "desktop"
    }
    Controls.RowAction {
      host: panel
      visible: resetGroup.canReset
      iconText: "󰆴"
      foreground: panel.danger
      text: panel.t("forgetWifi")
      enabled: !panel.model.syncBusy && !panel.live.storage.operation
      onClicked: panel.model.prompt = "forgetWifi"
    }
  }
}
