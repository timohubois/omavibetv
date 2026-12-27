import QtQuick
import QtQuick.Layouts
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui
import ".." as TV

Column {
  id: remote
  required property Item panel
  width: parent.width
  spacing: panel.spacing
  readonly property bool dragging: slider.dragging
  readonly property alias brightnessControl: brightnessRow
  readonly property var openPicker: [viewPicker, modePicker, timePicker].find(item => item.popupOpen)
  readonly property bool previewReady: preview.ready
  readonly property var displayed: preview.shown ?? panel.live.selection
  readonly property var currentView: viewPicker.menu ?? displayed
  function browse(direction) {
    const frame = currentView
    if (panel.live.hasModes)
      panel.live.chooseView(frame, 1 + (frame.page - 1 + frame.count + direction) % frame.count)
    else panel.live.control({op: "view", viewStep: direction, target: frame.target})
  }
  function adjustBrightness(direction) {
    panel.model.adjust(Util.clamp(panel.model.level + direction * slider.step, slider.minimum, slider.maximum))
  }

  // Distinguish missing consent from a failed feed and from a workspace
  // with no matching views (e.g. Agents filtered down to Details).
  function missing(shared) {
    return panel.live.sources.filter((s, i) => !(panel.live.available & (2 << i))
      && panel.live.shared.includes(s) === shared && !panel.live.unavailable.includes(s))
      .map(s => panel.t(s)).join(", ")
  }

  Column {
    id: display
    width: parent.width
    visible: panel.model.online && panel.home && panel.live.power && !panel.live.locked && !panel.live.pairing
    spacing: Style.space(6)
    Item {
      width: parent.width
      implicitHeight: preview.height + 2 * Style.space(6)
      Rectangle {
        anchors.centerIn: parent
        width: preview.width + 2 * Style.space(6)
        height: parent.height
        radius: Style.cornerRadius
        color: Util.alpha(panel.ink, 0.1)
        Rectangle {
          anchors.fill: parent
          anchors.margins: Style.space(6)
          color: Commons.Color.popups.background
        }
      }
      TV.DisplayPreview {
        id: preview
        live: panel.live
        anchors.centerIn: parent
        opened: panel.model.opened
      }
      Controls.Label {
        host: panel
        anchors.centerIn: preview
        width: preview.width - Style.space(20)
        horizontalAlignment: Text.AlignHCenter
        visible: preview.status !== Image.Ready
        text: panel.t(preview.failed || panel.live.stateData.setup ? "noPreview" : "loadingPreview")
      }
    }
    Controls.WorkspaceTabs {
      host: panel
      current: remote.currentView.target
      available: panel.live.available
      onChosen: value => panel.live.control({op: "view", workspace: value})
    }
    RowLayout {
      readonly property bool navigationRow: true
      width: parent.width
      visible: panel.live.hasViewPrefs
      height: Style.space(34)
      spacing: Style.space(6)
      Controls.IconAction {
        visible: remote.currentView.count > 1
        host: panel
        iconText: Commons.I18n.rightToLeft ? "󰅂" : "󰅁"
        Accessible.name: panel.t("previousView")
        onClicked: remote.browse(-1)
      }
      Controls.Picker {
        host: panel
        id: viewPicker
        Layout.fillWidth: true
        visible: panel.live.hasModes && remote.currentView.count > 1
        // Keep the entire list, not only its label, stable while the TV rotates.
        property var menu: null
        onPopupOpenChanged: menu = popupOpen ? remote.displayed : null
        readonly property bool selected: true
        Accessible.name: panel.t("selectView")
        options: Array.from({length: remote.currentView.count}, (_, i) => ({
          value: String(i + 1),
          label: remote.currentView.titles?.[i] || panel.t("numberedView").arg(Commons.I18n.formatNumber(i + 1))
        }))
        // Ui.Dropdown assigns value when choosing an option. Restore the
        // acknowledged page on close, including after a rejected request.
        Binding on value {
          when: !viewPicker.popupOpen
          restoreMode: Binding.RestoreNone
          value: String(remote.currentView.page)
        }
        onChanged: page => { if (menu) panel.live.chooseView(menu, Number(page)) }
      }
      Controls.Label {
        host: panel
        Layout.fillWidth: true
        visible: !viewPicker.visible
        horizontalAlignment: Text.AlignHCenter
        maximumLineCount: 1
        elide: Text.ElideRight
        text: remote.currentView.titles?.[remote.currentView.page - 1] ?? panel.workspaces[remote.currentView.target - 1]
      }
      Controls.IconAction {
        visible: remote.currentView.count > 1
        host: panel
        iconText: Commons.I18n.rightToLeft ? "󰅁" : "󰅂"
        Accessible.name: panel.t("nextView")
        onClicked: remote.browse(1)
      }
    }
    Controls.RowHint {
      host: panel
      readonly property string names: remote.missing(false)
      visible: !!names
      text: panel.t("enableWorkspaces").arg(names)
    }
    Controls.RowHint {
      host: panel
      readonly property string names: remote.missing(true)
      visible: !!names
      text: panel.t("missingViews").arg(names)
    }
    Controls.RowHint { host: panel; visible: panel.live.invalidWeatherCity; text: panel.t("weatherCityInvalid") }
    Controls.RowHint {
      host: panel
      visible: panel.pendingSources.length > 0
      text: panel.t("unavailable").arg(panel.pendingSources.map(s => panel.t("share." + s)).join(", "))
    }
  }
  Ui.PanelSeparator { visible: display.visible; foreground: panel.ink }
  RowLayout {
    id: modes
    width: parent.width
    visible: display.visible && panel.live.hasModes
    readonly property bool navigationRow: true
    spacing: Style.space(6)

    // Opening either menu captures the visible reading and its timing.
    // Polling must not retarget an action while a choice is in progress.
    readonly property var snapshot: ({
      frame: remote.displayed, mode: panel.live.mode, available: panel.live.available,
      seconds: panel.live.mode === 1 ? panel.live.resumeInterval(remote.displayed.target) : panel.live.workspaceSeconds
    })
    readonly property var current: modePicker.menu ?? timePicker.menu ?? snapshot
    Ui.PanelSectionHeader {
      text: panel.t("displayMode")
      foreground: panel.ink
      Layout.fillWidth: true
    }
    Controls.Picker {
      host: panel
      id: modePicker
      Layout.preferredWidth: Style.space(170)
      Accessible.name: panel.t("displayMode")
      property var menu: null
      onPopupOpenChanged: menu = popupOpen ? modes.snapshot : null
      options: [
        {value: "0", label: panel.t("static")},
        {value: "1", label: panel.t("rotateViews")},
        {value: "2", label: panel.t("rotation")}
      ].filter((o, i) => i === modes.current.mode || i === 0
        || (i === 1 ? modes.current.frame.count > 1 : modes.current.available !== 1))
      Binding on value {
        when: !modePicker.popupOpen
        restoreMode: Binding.RestoreNone
        value: String(modes.current.mode)
      }
      onChanged: mode => { if (menu) panel.live.setMode(Number(mode), menu.frame) }
    }
    Controls.Picker {
      host: panel
      id: timePicker
      Layout.preferredWidth: Style.space(70)
      visible: modes.current.mode > 0
      Accessible.name: panel.t("interval")
      property var menu: null
      onPopupOpenChanged: menu = popupOpen ? modes.snapshot : null
      options: (modes.current.mode === 1 ? [5, 10, 15, 30] : [5, 10, 30, 60])
        .map(v => ({value: String(v), label: panel.t("seconds").arg(Commons.I18n.formatNumber(v))}))
      Binding on value {
        when: !timePicker.popupOpen
        restoreMode: Binding.RestoreNone
        value: String(modes.current.seconds)
      }
      onChanged: seconds => {
        if (menu && menu.mode === panel.live.mode) panel.live.setMode(menu.mode, menu.frame, Number(seconds))
      }
    }
  }
  Column {
    width: parent.width
    visible: display.visible && !panel.live.hasModes
    spacing: Style.space(6)
    Controls.RowHint { host: panel; text: panel.t("updateModes") }
    Controls.SwitchRow {
      host: panel
      label: panel.t("rotation")
      description: panel.t("rotationHint")
      checked: panel.live.rotationSeconds > 0
      onClicked: panel.live.toggleRotation()
    }
    Controls.Options {
      host: panel
      visible: panel.live.rotationSeconds > 0
      values: [5, 10, 30, 60]
      labels: values.map(v => panel.t("seconds").arg(Commons.I18n.formatNumber(v)))
      current: panel.live.rotationSeconds
      onChosen: value => panel.live.control({op: "view", rotation: value})
    }
  }
  Column {
    visible: display.visible || (panel.home && !panel.model.paired && !!panel.model.port && !panel.model.sharing && !panel.model.foundId)
    width: parent.width
    spacing: Style.space(6)
    Item {
      width: parent.width
      implicitHeight: Math.max(brightnessHeader.implicitHeight, percent.implicitHeight)
      Ui.PanelSectionHeader {
        id: brightnessHeader
        text: panel.t("brightness")
        foreground: panel.ink
        anchors.verticalCenter: parent.verticalCenter
      }
      Controls.Label {
        host: panel
        id: percent
        text: panel.t("percent").arg(Commons.I18n.formatNumber(slider.dragging ? slider.liveValue : panel.model.level))
        color: Qt.darker(panel.ink, 1.4)
        font.pixelSize: Style.font.caption
        font.bold: true
        anchors.right: parent.right
        anchors.rightMargin: Style.space(6)
        anchors.verticalCenter: parent.verticalCenter
      }
    }
    Ui.CursorSurface {
      id: brightnessRow
      readonly property bool navigationTarget: true
      Accessible.role: Accessible.Slider
      Accessible.name: panel.t("brightness")
      Accessible.description: percent.text
      width: parent.width
      height: slider.implicitHeight + Style.spacing.controlGap
      enabled: panel.model.paired ? panel.model.online : (!panel.model.syncBusy && !!panel.model.port)
      opacity: enabled ? 1 : 0.45
      foreground: panel.ink
      hasCursor: enabled && panel.cursor === brightnessRow
      HoverHandler { onHoveredChanged: if (hovered) panel.hover(brightnessRow) }
      Ui.PanelSlider {
        id: slider
        bar: panel.bar
        anchors.fill: parent
        anchors.leftMargin: Style.space(6)
        anchors.rightMargin: Style.space(6)
        minimum: 5; maximum: 100; step: 5; integer: true
        value: panel.model.level
        onMoved: value => panel.model.adjust(value)
      }
    }
  }
}
