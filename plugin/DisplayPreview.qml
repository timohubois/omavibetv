import QtQuick
import Quickshell.Io
import qs.Commons

// Replay the last acknowledged frames locally. No screenshots, second
// collectors, or pairing overlays. The TV owns navigation and rotation.
Image {
  id: root
  required property Service live
  required property bool opened
  readonly property bool active: visible && opened && root.live.online && root.live.power && !root.live.locked && !root.live.pairing && !root.live.stateData.setup
  readonly property bool ready: status === Image.Ready && !delay.running && !render.job
  property bool failed: false
  cache: false
  asynchronous: false
  // Keep the full 2× raster. A 240px decode would blur it on HiDPI screens.
  width: Math.min(parent.width, Style.space(240))
  height: width
  readonly property string request: {
    if (!active || !root.live.stateData.colors || !root.live.hasViewPrefs) return ""
    const s = root.live.stateData, f = root.live.frames
    return JSON.stringify({workspace: root.live.workspace, rotation: root.live.rotationSeconds,
      layouts: s.layouts, intervals: s.intervals, visible: s.visible, viewIndex: root.live.viewIndex,
      viewCount: root.live.hasModes ? root.live.viewCount : undefined,
      agentPage: s.agentPage ?? 0, agents: f.agents?.value ?? [],
      agentAge: f.agents ? Math.max(0, Math.min(90, Math.floor((Date.now() - f.agents.time) / 1000))) : 0,
      system: f.system?.value ?? null, weather: f.weather?.value ?? null,
      colors: s.colors, clock: root.live.clock, hour12: s.hour12, font: s.font,
      signal: s.signal, clockSet: s.clockSet})
  }
  // Bind the frame identity to the exact replay input. Keep it alongside
  // the old PNG until a replacement is actually on screen. Never send
  // navigation tokens to the local renderer.
  readonly property var snapshot: request ? {input: request, frame: root.live.selection} : null
  property var frame: null
  readonly property var shown: status === Image.Ready ? frame : null
  onSnapshotChanged: {
    if (snapshot) delay.restart()
    else { delay.stop(); source = ""; frame = null; failed = false }
  }
  onStatusChanged: if (status === Image.Error) failed = true
  Timer {
    // Coalesce a reconnect's profile + telemetry acknowledgements.
    id: delay
    interval: 65
    onTriggered: {
      if (!root.snapshot || render.running) return
      render.job = root.snapshot
      render.stdinEnabled = true
      render.running = true
    }
  }
  Timer {
    running: root.active
    interval: 1000
    repeat: true
    property int minute: -1
    onTriggered: {
      const now = new Date().getMinutes()
      if (minute !== -1 && now !== minute) delay.restart()
      minute = now
    }
  }
  Process {
    id: render
    property var job: null
    property string png: ""
    property var titles: []
    command: ["/usr/bin/bash", root.live.script, "preview"]
    onStarted: { write(job.input + "\n"); stdinEnabled = false }
    stdout: SplitParser {
      onRead: function(line) {
        if (!line || line.length > 256000) return
        try {
          const e = JSON.parse(line)
          if (e.event !== "complete" || typeof e.png !== "string" || !/^iVBORw0KGgo[A-Za-z0-9+/]+=*$/.test(e.png)) return
          render.png = e.png
          if (Array.isArray(e.titles) && e.titles.length === render.job.frame.count && e.titles.length <= 128
              && e.titles.every(s => typeof s === "string" && /^[ -~]{1,48}$/.test(s) && s.trim() && !/[<>]/.test(s)))
            render.titles = e.titles.map(s => s.replace(/ - /g, " · "))
        } catch (_) {}
      }
    }
    onExited: function(code, status) {
      if (job === root.snapshot) {
        root.failed = !!(code || status || !png)
        root.source = root.failed ? "" : "data:image/png;base64," + png
        root.frame = root.failed ? null : Object.assign({titles}, job.frame)
      } else if (root.snapshot) delay.restart()
      job = null
      titles = []
      png = ""
    }
  }
  WheelHandler {
    enabled: root.active && root.live.available !== 1
    property int wheelAccumulator: 0
    onWheel: function(event) {
      const wheel = Util.wheelSteps(wheelAccumulator, event.angleDelta.y)
      wheelAccumulator = wheel.remainder
      if (wheel.steps) root.live.step(-wheel.steps)
    }
  }
  // Match the workspace hit areas to the firmware header, independent of panel mirroring.
  Repeater {
    model: 4
    delegate: MouseArea {
      required property int index
      enabled: root.ready && !!(root.live.available & (1 << index))
      x: root.width * (56 + index * 24) / 240 - width / 2
      y: root.height * 12 / 240
      width: root.width * 24 / 240
      height: root.height * 32 / 240
      cursorShape: Qt.PointingHandCursor
      onClicked: root.live.control({op: "view", workspace: index + 1})
    }
  }
}
