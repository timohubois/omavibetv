import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui as Ui

Ui.Panel {
  id: root
  moduleName: "omavibetv"
  ipcTarget: moduleName
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  function widget(id) {
    for (const section of Object.values(bar?.layoutConfig ?? {})) {
      const match = section.find(entry => entry.id === id)
      if (match) return match
    }
    return {}
  }
  readonly property var live: bar?.shell?.serviceFor(moduleName)
  readonly property var sessionLocked: bar?.sessionLocked
  readonly property var weather: widget("omarchy.weather")
  onLiveChanged: if (live) {
    live.setSessionLocked(sessionLocked)
    live.weatherSettings(weather)
  }
  onSessionLockedChanged: live?.setSessionLocked(sessionLocked)
  onWeatherChanged: live?.weatherSettings(weather)
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  Ui.BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "󰟴"
    Accessible.role: Accessible.Button
    Accessible.name: "OmaVibeTV"
    property int wheelAccumulator: 0
    readonly property bool shortcuts: !!root.live?.online && !root.live.pairing
    pressFeedbackButtons: shortcuts ? Qt.LeftButton | Qt.MiddleButton | Qt.RightButton : Qt.LeftButton
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.LeftButton) root.toggle()
      else if (shortcuts && mouseButton === Qt.MiddleButton) root.live.toggleRotation(manager.item?.displayed ?? root.live.selection)
      else if (shortcuts && mouseButton === Qt.RightButton) root.live.togglePower()
    }
    onWheelMoved: function(delta) {
      if (!shortcuts || root.live.locked || root.live.available === 1) return
      const wheel = Util.wheelSteps(wheelAccumulator, delta)
      wheelAccumulator = wheel.remainder
      if (wheel.steps) root.live.step(-wheel.steps)
    }
  }

  // The host can withdraw the service before it removes the bar widgets.
  Loader {
    id: manager
    active: !!root.live
    sourceComponent: Maintenance {
      id: managerModel
      live: root.live
      opened: root.opened
      theme: [Commons.Color.background, Commons.Color.foreground, Commons.Color.accent, Commons.Color.bar.active, Style.font.family, root.widget("omarchy.clock").format].join()
      readonly property var displayed: popup.loadedContent?.panel?.displayed

      Ui.KeyboardPanel {
        id: popup
        anchorItem: button
        owner: root
        bar: root.bar
        open: root.opened
        focusTarget: popup.loadedContent
        contentWidth: popup.fittedContentWidth(Style.space(380))
        contentHeight: popup.fittedContentHeight(popup.loadedContentHeight, Style.space(860))

        content: PanelContent {
          anchors.fill: parent
          manager: managerModel
          translations: strings
          bar: root.bar
          onDismissRequested: root.close()
          onTabRequested: direction => root.switchPanel(direction)
        }
      }
    }
  }
}
