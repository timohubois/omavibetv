import QtQuick
import Quickshell
import Quickshell.Io

Scope {
  id: root

  property bool blocked: false
  property bool automatic: true
  readonly property string state: pending === "update" ? "updating"
    : result === "updating" ? result : pending === "check" || pending === "auto" ? "checking" : result
  readonly property bool available: state === "available"
  readonly property bool busy: state === "checking" || state === "updating"

  function check() {
    if (!blocked && !busy && state !== "offlineInstall" && state !== "restart") run("check")
  }
  // The caller must obtain explicit confirmation before calling this.
  function update() {
    if (!blocked && available) run("update")
  }

  readonly property url scriptUrl: Qt.resolvedUrl("updates.sh")
  property string pending: ""
  property string result: "idle"
  property bool initialized: false
  property bool refreshDue: false

  function run(action) {
    if (pending) return
    const url = scriptUrl.toString()
    if (!url.startsWith("file:///")) { result = "offlineInstall"; return }
    pending = action
    job.command = ["/usr/bin/bash", decodeURIComponent(url.slice(7)), action, Quickshell.instanceId]
      .concat(action === "update" ? ["--confirm-plugin-update"] : [])
    job.running = true
  }
  function autoCheck() {
    if (!initialized || blocked || !automatic || result === "offlineInstall" || result === "restart") return
    if (pending) refreshDue = true
    else if (!busy) run("auto")
  }
  onBlockedChanged: autoCheck()
  onAutomaticChanged: autoCheck()
  Component.onCompleted: {
    initialized = true
    if (blocked || !automatic) run("status")
    else autoCheck()
  }

  // The launcher shares a 12-hour cache across plugin reloads. A timer only
  // needs to give it another opportunity while the shell remains up.
  Timer {
    interval: 6 * 60 * 60 * 1000
    repeat: true
    running: root.automatic && !root.blocked && root.state !== "offlineInstall" && root.state !== "restart"
    onTriggered: root.autoCheck()
  }
  Timer {
    interval: 1000
    repeat: true
    running: root.result === "updating" || root.result === "checking"
    onTriggered: root.run("status")
  }
  // A terminal update normally reloads us; also refresh the panel locally
  // if that reload did not happen. This never contacts the Git remote.
  Timer {
    interval: 60000
    repeat: true
    running: root.available
    onTriggered: root.run("status")
  }

  Process {
    id: job
    stdout: StdioCollector { id: output }
    onExited: function(code, status) {
      const value = output.text.trim()
      root.result = code === 0 && status === 0 && ["idle", "offlineInstall", "checking", "current",
        "available", "failed", "updating", "restart"].includes(value) ? value : "failed"
      root.pending = ""
      if (root.refreshDue) {
        root.refreshDue = false
        Qt.callLater(root.autoCheck)
      }
    }
  }
}
