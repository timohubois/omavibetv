import QtQuick
import qs.Commons
import qs.Ui as Ui

// Stay on the chosen workspace even while the TV rotates.
Column {
  required property Item panel
  id: workspaceEditor
  readonly property var viewKeys: [
    ["clock", "agentLimits", "weather"], ["limits", "details"],
    ["cpu", "memory", "network"], ["current", "forecast"]
  ]
  function selection() { return targetOptions.selection() }

  width: parent.width
  visible: panel.section === "workspaceSettings"
  enabled: panel.model.online && !panel.live.pairing && panel.live.hasViewPrefs
  spacing: Style.space(12)
  property int target: 1
  readonly property var prefs: Object.assign({}, panel.live.viewBase(target), panel.live.viewEdits[target])
  readonly property bool autoClock: target === 1 && prefs.layout === 0
  readonly property bool clockOnly: target === 1 && prefs.layout === 1
  readonly property string name: panel.workspaces[target - 1]

  Controls.WorkspaceTabs {
    host: panel
    id: targetOptions
    current: workspaceEditor.target
    onChosen: value => workspaceEditor.target = value
  }
  Controls.RowHint {
    host: panel
    visible: !(panel.live.available & (1 << (workspaceEditor.target - 1)))
    text: {
      const source = panel.live.sources[workspaceEditor.target - 2]
      if (!panel.live.shared.includes(source)) return panel.t("enableWorkspaces").arg(workspaceEditor.name)
      if (source === "weather" && panel.live.invalidWeatherCity) return panel.t("weatherCityInvalid")
      return panel.t(panel.live.unavailable.includes(source) ? "unavailable" : "missingViews").arg(workspaceEditor.name)
    }
  }
  Column {
    width: parent.width
    spacing: Style.space(6)
    Ui.PanelSectionHeader { text: panel.t("layout"); foreground: panel.ink }
    Controls.Options {
      host: panel
      values: [0, 1, 2]
      labels: [panel.t("auto"), panel.t("focus"), panel.t("duo")]
      current: workspaceEditor.prefs.layout
      onChosen: value => panel.live.editView(workspaceEditor.target, "layout", value)
    }
    Controls.RowHint {
      host: panel
      text: workspaceEditor.clockOnly ? panel.t("focusClock")
        : !workspaceEditor.prefs.layout ? panel.t("layout.auto." + workspaceEditor.target)
        : panel.t(workspaceEditor.prefs.layout === 1 ? "layout.focus" : "layout.duo")
    }
  }
  Column {
    width: parent.width
    spacing: Style.space(6)
    visible: !workspaceEditor.clockOnly && panel.live.mode === 2
    Ui.PanelSectionHeader { text: panel.t("onReturn"); foreground: panel.ink }
    Controls.Options {
      host: panel
      values: [false, true]
      labels: [panel.t("keepSelected"), panel.t("advanceOnVisit")]
      current: workspaceEditor.prefs.interval > 0
      onChosen: advance => panel.live.editView(workspaceEditor.target, "interval", advance ? panel.live.resumeInterval(workspaceEditor.target) : 0)
    }
  }
  Column {
    width: parent.width
    spacing: Style.space(4)
    visible: !workspaceEditor.clockOnly
    Ui.PanelSectionHeader { text: panel.t("shownViews").arg(workspaceEditor.name); foreground: panel.ink }
    Controls.RowHint { host: panel; text: panel.t(workspaceEditor.autoClock ? "summaryHint" : "viewHint") }
    Repeater {
      // Create switches from the same snapshot as their initial checked state.
      model: workspaceEditor.viewKeys[workspaceEditor.prefs.target - 1]
      delegate: Controls.SwitchRow {
        host: panel
        required property int index
        required property string modelData
        readonly property int bit: 1 << index
        label: panel.t("view." + modelData)
        description: panel.t("hint.view." + modelData)
        readonly property int mask: workspaceEditor.prefs.visible
        checked: !!(mask & bit)
        visible: !workspaceEditor.autoClock || bit !== 1
        enabled: workspaceEditor.autoClock || mask !== bit
        opacity: enabled ? 1 : 0.6
        onClicked: if (enabled) panel.live.editView(workspaceEditor.target, "visible", (mask ^ bit) || 1)
      }
    }
  }
  Controls.RowHint {
    host: panel
    visible: !panel.model.online || panel.live.pairing > 0
    text: panel.t(panel.model.online ? "error.pairing_busy" : "retryLive")
  }
}
