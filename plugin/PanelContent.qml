import QtQuick
import QtQuick.Controls
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui

Ui.PanelKeyCatcher {
  id: keys
  required property Maintenance manager
  required property QtObject translations
  property QtObject bar: null
  readonly property alias panel: panel
  signal dismissRequested()
  blocked: panel.editing || dialog.opened
  implicitHeight: panel.implicitHeight
  onCloseRequested: panel.back()
  onMoveRequested: (dx, dy) => panel.moveCursor(dx, dy)
  onActivateRequested: panel.activate()

  Ui.ConfirmDialog {
    id: dialog
    anchors.fill: parent
    z: 20
    opened: panel.confirming
    message: panel.dialogMessage()
    confirmText: panel.dialogAction()
    background: Commons.Color.popups.background
    foreground: panel.ink
    onOpenedChanged: {
      if (opened) { selectedIndex = 0; forceActiveFocus() }
      else keys.forceActiveFocus()
    }
    Keys.onPressed: event => { handleKey(event); event.accepted = true }
    onCanceled: panel.cancelDialog()
    onConfirmed: panel.acceptDialog()
  }

  Flickable {
    id: viewport
    anchors.fill: parent
    contentWidth: width
    contentHeight: panel.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    flickableDirection: Flickable.VerticalFlick
    interactive: contentHeight > height && !panel.dragging && !panel.dropdownOpen && !dialog.opened
    ScrollBar.vertical: ScrollBar { policy: viewport.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
    MaintenancePanel {
      id: panel
      width: viewport.width
      scrollable: viewport.contentHeight > viewport.height
      bar: keys.bar
      model: keys.manager
      strings: keys.translations
      onCloseRequested: keys.dismissRequested()
      onEditingFinished: keys.forceActiveFocus()
      onPageChanged: viewport.contentY = 0
      onSectionChanged: viewport.contentY = 0
      onReveal: function(item) {
        const y = item.mapToItem(panel, 0, 0).y
        const margin = Style.space(6)
        if (y < viewport.contentY + margin) Util.clampContentY(viewport, y - margin)
        else if (y + item.height + margin > viewport.contentY + viewport.height)
          Util.clampContentY(viewport, y + item.height + margin - viewport.height)
      }
    }
  }
}
