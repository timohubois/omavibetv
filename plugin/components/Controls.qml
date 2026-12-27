import QtQuick
import QtQuick.Layouts
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui

// All instances use the owning panel's focus, spacing and color state.
QtObject {
  component Label: Text {
    required property Item host
    textFormat: Text.PlainText
    color: host.ink
    font.family: Style.font.family
    font.pixelSize: Style.font.body
    wrapMode: Text.Wrap
  }
  component Action: Ui.Button {
    required property Item host
    id: control
    width: host.width
    foreground: host.ink
    accent: host.accent
    opacity: enabled ? 1 : 0.45
    readonly property bool navigationTarget: true
    property bool cursorOnHover: true
    hasCursor: enabled && host.cursor === control
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: if (visible && enabled && !host.confirming) control.clicked()
    onHovered: hovered => { if (hovered && cursorOnHover) host.hover(control) }
  }
  component RowAction: Action {
    leftAlign: true
    horizontalPadding: host.rowInset
  }
  component CompactAction: Action {
    fontSize: Style.font.bodySmall
    iconSize: fontSize
    horizontalPadding: Style.space(3)
    bordered: true
  }
  // HeroButton opens a tooltip even with an empty caption. Use the kit's
  // outlined icon action instead, with a nonvisual name.
  component IconAction: Ui.PanelActionButton {
    required property Item host
    id: icon
    readonly property bool navigationTarget: true
    size: Style.space(34)
    fontSize: Style.font.heading
    foreground: Qt.darker(host.ink, 1.4)
    hasCursor: enabled && host.cursor === icon
    outlined: true
    Accessible.role: Accessible.Button
    Accessible.onPressAction: if (visible && enabled && !host.confirming) icon.clicked()
    onHovered: hovered => { if (hovered) host.hover(icon) }
  }
  component Picker: Ui.Dropdown {
    required property Item host
    id: picker
    readonly property bool navigationTarget: true
    function clicked() { toggle() }
    foreground: host.ink
    accent: host.accent
    hasCursor: host.cursor === picker
    onHovered: hovered => { if (hovered) host.hover(picker) }
    onPopupOpenChanged: if (!popupOpen) host.editingFinished()
    onVisibleChanged: if (!visible && popupOpen) close()
  }
  component Hint: Label {
    width: host.width
    color: host.secondary
    font.pixelSize: Style.font.bodySmall
  }
  // As in MV7+, the entire row owns input. Only the trailing switch paints state.
  component SwitchRow: Ui.CursorSurface {
    required property Item host
    id: toggle
    required property string label
    required property string description
    required property bool checked
    signal clicked()
    width: host.width
    implicitHeight: Math.max(Style.space(30), track.height + Style.space(8), labels.implicitHeight + Style.space(8))
    foreground: host.ink
    readonly property bool navigationTarget: true
    hasCursor: enabled && host.cursor === toggle
    opacity: enabled ? 1 : 0.45
    Accessible.role: Accessible.CheckBox
    Accessible.name: label
    Accessible.description: description
    Accessible.checkable: true
    Accessible.checked: checked
    Accessible.onPressAction: if (visible && enabled && !host.confirming) toggle.clicked()
    Column {
      id: labels
      anchors.left: parent.left
      anchors.leftMargin: host.rowInset
      anchors.right: track.left
      anchors.rightMargin: Style.space(8)
      anchors.verticalCenter: parent.verticalCenter
      spacing: Style.spacing.xs
      Label { host: toggle.host; width: parent.width; text: toggle.label }
      Hint { host: toggle.host; width: parent.width; visible: !!text; text: toggle.description }
    }
    Ui.ToggleSwitch {
      id: track
      anchors.right: parent.right
      anchors.rightMargin: host.rowInset
      anchors.verticalCenter: parent.verticalCenter
      checked: toggle.checked
      interactive: false
      foreground: host.ink
    }
    MouseArea {
      anchors.fill: parent
      cursorShape: Qt.PointingHandCursor
      onClicked: toggle.clicked()
    }
    HoverHandler { onHoveredChanged: if (hovered) host.hover(toggle) }
  }
  component PairRemember: SwitchRow {
    property bool selected: true
    label: host.t("remember")
    enabled: host.live.storage.available && !host.live.storage.saved && !host.live.storage.operation && !host.model.syncBusy
    checked: selected && host.live.storage.available && !host.live.storage.saved
    description: host.live.storage.saved ? host.t(host.live.storage.unreadable ? "error.secret_recall_failed" : "otherDisplay")
      : !host.live.storage.available ? host.t("sessionOnly") : host.t("rememberPairing")
    onClicked: selected = !selected
  }
  component Options: Row {
    required property Item host
    id: options
    readonly property bool navigationRow: true
    readonly property int chipWidth: values.length ? Math.floor((width - spacing * (values.length - 1)) / values.length) : 0
    required property var values
    required property var labels
    required property var current
    property int available: -1
    property var icons: []
    signal chosen(var value)
    function selection() {
      const item = choices.itemAt(values.indexOf(current))
      return item?.enabled ? item : null
    }
    x: icons.length ? 0 : host.rowInset
    width: host.width - 2 * x
    spacing: Style.space(4)
    Repeater {
      id: choices
      model: options.values
      delegate: CompactAction {
        host: options.host
        required property int index
        required property var modelData
        // Whole-pixel borders, with MV7+'s trailing remainder.
        width: index === options.values.length - 1
          ? options.width - (options.chipWidth + options.spacing) * index
          : options.chipWidth
        text: options.labels[index] || ""
        iconText: options.icons[index] || ""
        bordered: !iconText
        iconSize: iconText ? Style.font.icon : fontSize
        selected: modelData === options.current
        enabled: !!(options.available & (1 << index))
        onClicked: options.chosen(modelData)
      }
    }
  }
  component WorkspaceTabs: Options {
    values: [1, 2, 3, 4]
    labels: host.workspaces
    icons: ["󰕮", "󰚩", "", ""]
  }
  component Editor: Ui.TextField {
    required property Item host
    id: field
    width: host.width
    foreground: host.ink
    readonly property bool navigationTarget: true
    hasCursor: host.cursor === field
    function clicked() { forceActiveFocus() }
    onActiveFocusChanged: if (activeFocus) { host.cursor = field; host.reveal(field) }
    Keys.onEscapePressed: host.back()
    Keys.onUpPressed: { host.editingFinished(); host.moveCursor(0, -1) }
    Keys.onDownPressed: { host.editingFinished(); host.moveCursor(0, 1) }
    Keys.onTabPressed: { host.editingFinished(); host.moveCursor(0, 1) }
    Keys.onBacktabPressed: { host.editingFinished(); host.moveCursor(0, -1) }
  }
  component RowHint: Hint {
    x: host.rowInset
    width: host.width - 2 * x
  }
  component Detail: RowLayout {
    id: detail
    required property Item host
    required property string label
    required property string value
    x: host.rowInset
    width: host.width - 2 * x
    Label { host: detail.host; text: parent.label; color: host.secondary; Layout.fillWidth: true; Layout.minimumHeight: Style.space(26); verticalAlignment: Text.AlignVCenter }
    Label { host: detail.host; text: parent.value; Layout.maximumWidth: parent.width * 0.68; horizontalAlignment: Text.AlignRight }
  }
}
