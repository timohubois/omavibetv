import QtQuick
import Quickshell
import qs.Commons as Commons
import "plugin" as TV
import "plugin/Protocol.js" as Protocol

ShellRoot {
  id: root
  TV.Service { id: session }
  property int step: 0
  property int accessAttempts: 0
  property bool reopened: false
  property bool changedBackup: false
  property bool closedDuringTest: false
  property bool removedDuringReview: false
  property var ui: first
  readonly property string stock: Quickshell.env("TV_STOCK")
  readonly property string other: Quickshell.env("TV_OTHER")
  readonly property string key: Quickshell.env("TV_KEY")
  readonly property string receipt: Quickshell.env("TV_RECEIPT")
  function scanRecovery(ready, receipts = ui.recoveryByDevice) {
    const expected = ui.custom ? receipt : key
    ui.scanned({event: "complete", candidates: ui.ports, usbRestore: ui.writable, usbInstall: ui.canInstall,
                pending: ui.pending, recoverable: ui.recoverable, recoveryReady: true,
                recoveryKeys: ready ? [other, expected] : [other], recoveryByDevice: receipts})
  }
  function action(key) { return panel.controls(panel, []).find(item => item.text === strings.t(key)) }
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("plugin/i18n") }
  Window {
    visible: true; width: 380; height: 640
    TV.MaintenancePanel { id: panel; width: 348; model: root.ui; strings: strings }
  }
  TV.Maintenance { id: first; live: session; opened: false }
  TV.Maintenance { id: second; live: session; opened: false }
  Timer {
    interval: 40; repeat: true; running: true
    onTriggered: {
      const c = root.ui
      if (c.operation) return
      console.log(root.step, c.page, c.failure)
      switch (root.step) {
      case 0:
        if (Protocol.firmwareName("") || Protocol.firmwareName("<img>")
            || Protocol.port("/dev/ttyUSB0;cmd") || Protocol.id("<img>")
            || Protocol.scan({event:"complete", candidates:["<img>"], usbRestore:true, pending:[]})
            || Protocol.errorCode({event:"error",code:"<img>"}) !== "unexpected_failure") return Qt.quit()
        const status = { event: "complete", device: "0123456789abcdef0123456789abcdef",
                         ip: "192.168.1.50", brightness: 55, firmware: "0.8.7-dev" }
        const hash = Quickshell.env("TV_HASH")
        const peerId = "f".repeat(32)
        const wrongTv = root.key.replace(status.device, peerId)
        const wrongVersion = status.device + "-" + hash + "-other1"
        const board = {event:"complete", device:status.device, board:"esp8266-smalltv-st7789", flashBytes:4194304,
          stock:true, applicationSha256:hash, firmware:root.stock, recoveryKey:root.key}
        const prepared = {event:"complete", operation:"prepare", device:status.device, firmware:root.stock,
          recoveryKey:root.key, recoveryReady:true}
        const detectedBackup = {event:"complete", candidates:[], usbRestore:true, usbInstall:true, pending:[status.device],
            recoverable:[], recoveryReady:true, recoveryKeys:[root.key, root.other, wrongTv], recoveryByDevice:{[status.device]:root.other}}
        if (Protocol.device(board) !== "stock" || !Protocol.prepared(prepared, status.device, root.key)
            || !Protocol.scan(detectedBackup) || !Protocol.scan(Object.assign({}, detectedBackup, {recoveryReady:false, recoveryKeys:[]}))) return Qt.quit()
        for (const version of ["", "usb", "a..1", "1/2", "é1", "1".repeat(33), "1\n", "_1", "<img>"]) {
          const key = status.device + "-" + hash + "-" + version
          if (Protocol.recoveryVersion(key) || Protocol.device(Object.assign({}, board, {firmware:version, recoveryKey:key}))) return Qt.quit()
        }
        if (Protocol.recoveryVersion(status.device + "-" + hash + "-" + "1".repeat(32)) !== "1".repeat(32)
            || [{stock:undefined}, {stock:"true"}, {applicationSha256:hash.toUpperCase()}, {firmware:"other"}, {device:peerId}]
              .some(bad => Protocol.device(Object.assign({}, board, bad)))
            || [{device:peerId}, {operation:"install"}, {firmware:"other"}, {recoveryReady:"true"}, {recoveryReady:false}]
              .some(bad => Protocol.prepared(Object.assign({}, prepared, bad), status.device, root.key))
            || [{recoveryReady:"true"}, {recoveryReady:false}, {recoveryKeys:[]},
            {recoveryKeys:[root.key, root.key]}, {recoveryKeys:["1.0.51"]}, {recoveryByDevice:[]},
            {recoveryByDevice:{"bad":"1.0.50"}}, {recoveryByDevice:{[status.device]:wrongTv}}, {recoveryByDevice:{[status.device]:"../1.0.58"}}]
            .some(bad => Protocol.scan(Object.assign({}, detectedBackup, bad)))) return Qt.quit()
        const restore = {event:"complete", operation:"simulate-restore", simulated:true, verifiedBytes:4194304,
          firmware:root.stock, recoveryKey:root.key}
        const install = Object.assign({}, restore, {operation:"simulate-install", firmware:"1.0.0", recovered:root.stock,
          applicationSha256:"e6a7be5289674969aa9f839f588c7b05fc0b9d1fc139d970acb79633339a95c3"})
        for (const applicationSha256 of ["5dd0b7354ed316c0edac91bcd0e0591ba8b311d385ce06eba34433678e3cf348",
                                         "a07f3b0115a8d7a9b1dc38b60ab91a9dd5f685f2248859952af8628a3e63a5b9",
                                         "2b17981d7109acaebef6ff8517cdb1b063156fea56ef4f0dd4027d1c3baa2551",
                                         "281a3eb0c6367b8768d31ad7db2d3527452d3a4107ba257f8e407ec16ffd71b5",
                                         "3368f85709b938d17ccce6ca04117e03281790ff6018f9a6a4c5f5709638e99b",
                                         "3aa010837ac2d1620295a79d6db8a5059db016beaad1b1e6f1f32ffc1bb1c22f"]) {
          const earlier = Object.assign({}, install, {applicationSha256})
          if (!Protocol.customImage(earlier) || Protocol.verified(earlier, true, true, root.key)) return Qt.quit()
        }
        if (!Protocol.verified(restore, true, false, root.key) || !Protocol.verified(install, true, true, root.key)
            || Protocol.verified(Object.assign({}, restore, {firmware:"other"}), true, false, root.key)
            || Protocol.verified(Object.assign({}, install, {recovered:"other"}), true, true, root.key)
            || Protocol.customImage(Object.assign({}, install, {firmware:"0.9.5-dev"}))
            || Protocol.customImage(Object.assign({}, install, {applicationSha256:"e866bc83737dc6e8dbba9483095b32da810b7f181562c3e8fbfdce78ede21b66"}))) return Qt.quit()
        const job = {event:"job", id:"a".repeat(36), operation:"resume-restore", device:status.device, recoveryKey:root.key}
        const physical = Object.assign({}, restore, {simulated:false, device:status.device, operation:job.operation})
        const completion = (header, event) => Protocol.job([header, event, {event:"exit", code:0}, {event:"status", active:false}])
        if (completion(job, physical).page !== "restored" || completion(job, Object.assign({}, physical, {device:peerId})).page !== "failed"
            || Protocol.job([Object.assign({}, job, {recoveryKey:wrongTv}), {event:"status", active:true}])
            || Protocol.job([job, {event:"status", active:false}]).error !== "interrupted") return Qt.quit()
        for (const recoveryKey of [root.other, wrongTv, wrongVersion, "1.0.50", "1.0.58", "../bad", undefined]) {
          if (Protocol.device(Object.assign({}, board, {recoveryKey}))
              || Protocol.prepared(Object.assign({}, prepared, {recoveryKey}), status.device, root.key)
              || Protocol.verified(Object.assign({}, restore, {recoveryKey}), true, false, root.key)
              || Protocol.verified(Object.assign({}, install, {recoveryKey}), true, true, root.key)
              || completion(job, Object.assign({}, physical, {recoveryKey})).page !== "failed") return Qt.quit()
        }
        for (const recoveryVersion of ["1.0.50", "1.0.58"]) {
          const old = Object.assign({}, job, {recoveryVersion, recoveryKey:undefined})
          const done = Object.assign({}, physical, {firmware:recoveryVersion, recoveryKey:undefined})
          if (completion(old, done).page !== "restored" || completion(Object.assign({}, old, {recoveryKey:recoveryVersion}), done).page !== "failed"
              || !Protocol.scan(Object.assign({}, detectedBackup, {recoveryKeys:[recoveryVersion], recoveryByDevice:{[status.device]:recoveryVersion}}))
              || Protocol.prepared(Object.assign({}, prepared, {firmware:recoveryVersion, recoveryKey:recoveryVersion}), status.device, recoveryVersion)) return Qt.quit()
        }
        if (!Protocol.network(status, status.device)) return Qt.quit()
        for (const firmware of ["0.8.8-dev", "0.8.9-dev", "0.9.0-dev", "0.9.1-dev", "0.9.2-dev", "0.9.3-dev", "0.9.4-dev", "0.9.5-dev", "1.0.0"]) {
          const lockedStatus = Object.assign({}, status, { firmware })
          if (Protocol.network(lockedStatus, status.device)) return Qt.quit()
          Object.assign(lockedStatus, { lockFollow: true, locked: false, saveFailed: false, resumeIntervals: [5,10,15,30] })
          if (firmware === "0.9.0-dev" || firmware === "0.9.1-dev" || firmware === "0.9.2-dev" || firmware === "0.9.3-dev" || firmware === "0.9.4-dev" || firmware === "0.9.5-dev" || firmware === "1.0.0") {
            if (Protocol.network(lockedStatus, status.device)) return Qt.quit()
            Object.assign(lockedStatus, { mode: 2, workspaceSeconds: 30, viewToken: 2147483647, rotation: 30 })
          }
          if (!Protocol.network(lockedStatus, status.device)
              || [{ lockFollow: 1 }, { locked: "false" }, { saveFailed: null }, { resumeIntervals: [5,10,15] },
                  { resumeIntervals: [0,5,10,30] }, { resumeIntervals: [5,10,20,30] }]
                  .some(bad => Protocol.network(Object.assign({}, lockedStatus, bad), status.device))) return Qt.quit()
        }
        c.opened = true
        break
      case 1:
        if (c.page !== "empty") return
        break
      case 2:
        if (c.page !== "device" || c.port !== "/dev/ttyUSB7" || c.device) return
        if (c.lockedNode) {
          const access = () => panel.controls(panel, []).find(item => item.text === strings.t("usbAccess").arg(c.port))
          if (c.lockedNode !== "123" || action("check") || !access()) return Qt.quit()
          c.check()
          c.authorize()
          if (c.operation) return Qt.quit()
          access().clicked()
          if (!panel.confirming || !panel.dialogMessage().includes(c.port)
              || !panel.dialogMessage().includes("unplugged") || panel.dialogAction() !== strings.t("confirmAccess")) return Qt.quit()
          c.prompt = "" // Cancel before the system prompt.
          panel.acceptDialog()
          if (c.operation) return Qt.quit()
          if (c.accessFailure !== ["", "usb_access_cancelled", "usb_access_failed"][root.accessAttempts]) return Qt.quit()
          if (!root.accessAttempts) {
            const detected = {event:"complete", candidates:[c.port], usbRestore:true, usbInstall:true, pending:[], recoverable:[],
                              recoveryReady:true, recoveryKeys:[root.other], recoveryByDevice:{}}
            for (const usbAccess of [false, [], {"/dev/ttyUSB2":"1"}, {[c.port]:1}, {[c.port]:"123;bad"}])
              if (Protocol.scan(Object.assign({}, detected, {usbAccess}))) return Qt.quit()
            access().clicked()
            c.scanned(Object.assign({}, detected, {usbAccess:{[c.port]:"124"}}))
            panel.acceptDialog()
            if (panel.confirming || c.operation || c.lockedNode !== "124") return Qt.quit()
            c.scanned(Object.assign({}, detected, {usbAccess:{[c.port]:"123"}}))
          }
          access().clicked()
          panel.acceptDialog()
          if (panel.confirming || c.operation !== "authorize") return Qt.quit()
          if (++root.accessAttempts === 1) {
            c.opened = false // Polkit took keyboard focus.
            c.opened = true
          }
          return
        }
        if (!action("check") || c.accessFailure || root.accessAttempts !== 3) return Qt.quit()
        c.check()
        break
      case 3:
        if (c.page !== "verified") return
        if (!c.stock || c.custom || c.upgrade || c.reinstall || c.keepSettings || c.verifiedUsb || c.needsUpgrade
            || Protocol.firmwareName(c.firmware, c.stock) !== "VibeTV " + root.stock || c.recoveryKey !== root.key) return Qt.quit()
        if (!c.recoveryReady) {
          c.rehearse()
          if (c.operation || action("rehearse") || !panel.explanation().includes("restart over USB")) return Qt.quit()
          panel.moveCursor(0, 1)
          if (!panel.cursor || panel.cursor !== action("prepare")) return Qt.quit()
          panel.activate()
          if (c.operation !== "prepare" || c.page !== "preparing" || panel.cursor) return Qt.quit()
          root.step = 46
          return
        }
        c.rehearse()
        break
      case 46:
        if (c.failure) {
          if (c.page !== "error" || c.recoveryReady || c.failure !== "stock_assets_unavailable"
              || !panel.explanation().includes("$XDG_STATE_HOME/omavibetv/recovery/mini-classic.json")) return Qt.quit()
          for (const error of ["recovery_exists_invalid", "recovery_write_failed", "unsafe_recovery_state", "package_digest_mismatch"]) {
            c.fail(error)
            if (!panel.explanation().includes("$XDG_STATE_HOME/omavibetv/recovery")) return Qt.quit()
          }
          c.dismiss()
          root.step = 2
          return
        }
        if (!c.recoveryReady || c.page !== "verified" || panel.cursor || action("prepare") || !action("rehearse")) return Qt.quit()
        c.prepare()
        if (c.operation) return Qt.quit()
        root.step = 3
        return
      case 4:
        if (c.page !== "ready") return
        if (root.reopened) break
        c.failure = "sync_unconfirmed"
        c.review("")
        if (c.failure) return Qt.quit()
        c.prompt = "flash"
        c.failure = "sync_unconfirmed"
        if (!panel.dialogMessage().includes("factory reset") || !panel.dialogMessage().includes("VibeTV " + root.stock)
            || panel.explanation() !== panel.dialogMessage()) return Qt.quit()
        c.failure = c.prompt = ""
        c.confirm()
        if (c.operation || c.page !== "review") return Qt.quit()
        c.acknowledged = true
        c.opened = false
        if (c.acknowledged || c.page === "review") return Qt.quit()
        root.reopened = true
        c.opened = true
        root.step = 2
        return
      case 5:
        c.review("")
        c.acknowledged = true
        c.confirm()
        c.confirm()
        break
      case 6:
        if (c.page !== "restoring" || !c.step) return
        c.opened = false
        root.ui = second
        second.opened = true
        break
      case 7:
        if (c.page !== "restoring" || !c.step || c.step.phase !== "filesystem") return
        if (!panel.explanation().includes("VibeTV " + root.stock)) return Qt.quit()
        break
      case 8:
        if (c.page !== "failed" || c.failure !== "flash_write_failed") return
        if (c.firmware || c.recoveryKey !== root.key) return Qt.quit()
        c.dismiss()
        break
      case 9:
        if (c.page !== "device" || c.pending.length !== 1) return
        const receipts = c.recoveryByDevice
        root.scanRecovery(true, {})
        c.review(c.pending[0])
        if (c.reviewing || c.readyMarkers.length || !panel.explanation().includes("No record")) return Qt.quit()
        const peer = "f".repeat(32)
        const peerKey = root.other.replace(c.pending[0], peer)
        const mixed = {event:"complete", candidates:c.ports, usbRestore:true, usbInstall:true,
          recoveryReady:true, recoveryKeys:[peerKey], pending:[c.pending[0]], recoverable:[peer],
          recoveryByDevice:{[c.pending[0]]:root.key, [peer]:peerKey}}
        c.scanned(mixed)
        c.review(c.pending[0])
        if (c.reviewing || c.readyMarkers.join() !== peer || c.operation) return Qt.quit()
        const pendingScan = Object.assign({}, mixed, {recoverable:[], recoveryByDevice:receipts, recoveryKeys:[root.key,root.other]})
        c.scanned(pendingScan)
        const resumeText = strings.t("resume").arg(c.pending[0].slice(-8))
        panel.cursor = panel.controls(panel, []).find(item => item.text === resumeText)
        c.scanned(JSON.parse(JSON.stringify(pendingScan)))
        if (!panel.cursor || !panel.controls(panel, []).includes(panel.cursor)) return Qt.quit()
        panel.activate()
        if (c.reviewing || c.operation !== "rehearse" || c.acknowledged) return Qt.quit()
        root.step = 48
        return
      case 48:
        if (!c.reviewing || !c.resume || !c.targetMatches || c.recoveryKey !== root.key) return Qt.quit()
        c.acknowledged = true
        c.prompt = "flash"
        if (!panel.dialogMessage().includes("VibeTV " + root.stock)) return Qt.quit()
        root.scanRecovery(true, {[c.device]:root.other})
        c.confirm()
        if (c.operation || c.reviewing || c.acknowledged || c.prompt || c.resume) return Qt.quit()
        root.scanRecovery(true, {[c.pending[0]]:root.key})
        c.review(c.pending[0])
        break
      case 49:
        if (!c.reviewing || !c.resume || c.acknowledged) return Qt.quit()
        c.acknowledged = true
        c.prompt = "flash"
        root.scanRecovery(false)
        c.review(c.pending[0])
        if (c.resume || c.reviewing || c.acknowledged || c.prompt || c.page !== "device"
            || !panel.explanation().includes("VibeTV " + root.stock) || panel.explanation().includes(root.key) || !action("rescan")) return Qt.quit()
        root.scanRecovery(true)
        c.review(c.pending[0])
        break
      case 50:
        if (!c.resume || !c.reviewing || c.acknowledged) return Qt.quit()
        c.acknowledged = true
        c.confirm()
        root.step = 10
        return
      case 10:
        if (c.page !== "restored") return
        c.dismiss()
        break
      case 11:
        if (c.page !== "device" || c.pending.length) return
        c.check()
        break
      case 12:
        if (c.page !== "verified" || c.custom || !c.canInstall) return Qt.quit()
        c.rehearse()
        break
      case 13:
        if (c.page !== "ready") return Qt.quit()
        c.testInstall()
        if (!root.closedDuringTest) {
          root.closedDuringTest = true
          c.opened = false
          c.opened = true
          root.step = 11
          return
        }
        break
      case 14:
        if (c.page !== "reviewInstall" || c.acknowledged || action("confirmInstall") || !action("acknowledge")
            || panel.reviewWarning() !== strings.t("reviewInstall.body")) return Qt.quit()
        if (!root.removedDuringReview) {
          root.removedDuringReview = true
          action("acknowledge").clicked()
          if (!action("confirmInstall")) return Qt.quit()
          c.prompt = "flash"
          root.scanRecovery(false)
          c.confirm()
          c.testInstall()
          if (c.operation || c.acknowledged || c.prompt || c.page !== "verified" || !action("prepare")) return Qt.quit()
          root.scanRecovery(true)
          c.rehearse()
          root.step = 13
          return
        }
        c.confirm()
        if (c.operation) return Qt.quit()
        c.acknowledged = true
        c.confirm()
        c.confirm()
        break
      case 15:
        if (c.page !== "installed" || c.synced) return
        if (!c.custom || Protocol.firmwareName(c.firmware) !== "OmaVibeTV 1.0.0") return Qt.quit()
        c.dismiss()
        break
      case 16:
        if (!c.dashboard || c.recoverable.length !== 1) return
        if (c.firmware || c.device || c.savedId !== c.recoverable[0] || !c.canSync || c.foundId) return Qt.quit()
        c.connectDisplay()
        if (c.operation) return Qt.quit()
        c.review(c.savedId)
        if (!c.dashboard || c.resume) return Qt.quit()
        const scan = { event: "complete", usbInstall: true, usbRestore: true, candidates: [],
                       pending: [], recoverable: [c.savedId], recoveryReady: true,
                       recoveryKeys: [root.other, root.receipt], recoveryByDevice: {[c.savedId]:root.receipt} }
        c.scanned(scan)
        if (!c.dashboard || c.canSync || !c.canPair) return Qt.quit()
        scan.candidates = ["/dev/ttyUSB2", "/dev/ttyUSB7"]
        scan.usbAccess = {"/dev/ttyUSB2":"222"}
        c.scanned(scan)
        if (!c.dashboard || c.canSync || c.port || c.foundId) return Qt.quit()
        c.choose(c.savedId, "/dev/ttyUSB2")
        c.sync()
        if (c.canSync || c.operation || !action("manage") || action("sync")) return Qt.quit()
        action("manage").clicked()
        c.review(c.savedId)
        if (c.page !== "device" || action("check") || c.reviewing) return Qt.quit()
        c.back()
        c.choose(c.savedId, "/dev/ttyUSB7")
        panel.moveCursor(1, 0)
        if (!panel.cursor || c.brightness !== 20) return Qt.quit()
        panel.moveCursor(0, 1) // Second adapter
        panel.moveCursor(0, 1) // Brightness
        if (panel.cursor?.Accessible.role !== Accessible.Slider) return Qt.quit()
        panel.moveCursor(1, 0)
        if (c.brightness !== 25) return Qt.quit()
        panel.moveCursor(0, 1)
        const setup = panel.cursor
        c.operation = "scan"
        if (!setup || !setup.enabled || setup.opacity !== 1) return Qt.quit()
        c.operation = ""
        panel.activate()
        if (!c.sharing || panel.cursor) return Qt.quit()
        c.sharing = false
        c.brightness = 47
        if (c.operation || !c.canSync) return Qt.quit()
        c.sync()
        c.sync()
        break
      case 17:
        if (!c.dashboard || c.failure !== "wrong_device" || c.firmware || c.lastSync) return Qt.quit()
        c.sync()
        break
      case 18:
        if (!c.dashboard || !c.custom || !c.synced || c.wifiSaved || c.lastSync?.brightness !== 47
            || Protocol.firmwareName(c.firmware) !== "OmaVibeTV 1.0.0") return Qt.quit()
        c.maintain()
        if (c.page !== "verified") return Qt.quit()
        c.back()
        if (!c.dashboard || !c.custom) return Qt.quit()
        c.pair()
        if (c.operation) return Qt.quit()
        c.sharing = true
        const options = panel.controls(panel, [])
        if (!options.find(item => item.label === strings.t("remember"))?.checked) return Qt.quit()
        options.find(item => item.text === strings.t("wifiConfirm")).clicked()
        break
      case 19:
        if (!c.online || session.storage.operation) return
        if (session.storage.saved || session.storage.failure !== "secret_save_failed") return Qt.quit()
        c.adjust(35)
        c.adjust(40)
        c.adjust(55)
        break
      case 20:
        if (session.confirmed !== 55) return
        if (!c.paired || c.level !== 55 || session.device !== c.savedId) return Qt.quit()
        panel.moveCursor(0, 1)
        panel.activate()
        if (panel.section !== "settings" || !c.paired) return Qt.quit()
        panel.back()
        session.confirmed = 50
        session.pump(true)
        root.step = 40
        return
      case 40:
        if (session.confirmed !== 55) return
        if (!c.online || c.level !== 55) return Qt.quit()
        c.adjust(60)
        root.step = 21
        return
      case 21:
        if (c.online) return
        if (!c.paired || c.level !== 55) return Qt.quit()
        c.theme = "changed"
        break
      case 22:
        if (!c.online) return
        session.stop()
        if (c.online || c.paired || c.brightness !== 47) return Qt.quit()
        c.opened = false
        root.ui = first
        first.opened = true
        break
      case 23:
        if (!c.dashboard) return
        if (c.device || c.firmware || c.synced || c.brightness !== 47 || !c.lastSync || c.foundId) return Qt.quit()
        c.maintain()
        if (c.page !== "device") return Qt.quit()
        c.check()
        break
      case 24:
        if (c.firmware !== "0.9.5-dev" || !Protocol.keepsSettings(c.firmware)) return Qt.quit()
        if (!c.upgrade || !c.needsUpgrade || !c.dashboard || !c.custom || !c.synced || c.freeHeap !== 40000 || c.brightness !== 20) return Qt.quit()
        c.maintain()
        root.scanRecovery(true, {})
        c.prepare()
        c.rehearse()
        if (c.operation || c.recoveryReady || c.recoveryKey || action("rehearse")
            || !panel.explanation().includes("No record")) return Qt.quit()
        root.scanRecovery(false, {[c.device]:root.receipt})
        c.prepare()
        c.rehearse()
        if (c.operation || action("prepare") || action("rehearse") || !action("rescan")
            || !panel.explanation().includes("$XDG_STATE_HOME/omavibetv/recovery")) return Qt.quit()
        action("rescan").clicked()
        root.step = 47
        return
      case 47:
        if (!c.recoveryReady || !c.upgrade || c.page !== "verified") return Qt.quit()
        c.rehearse()
        root.step = 25
        return
      case 25:
        if (c.page !== "ready") return Qt.quit()
        c.review("")
        if (c.page !== "review" || c.resume || c.acknowledged || c.recoveryKey !== root.receipt) return Qt.quit()
        if (!root.changedBackup) {
          root.changedBackup = true
          c.acknowledged = true
          c.prompt = "flash"
          root.scanRecovery(true, {[c.device]:root.other})
          c.confirm()
          c.testInstall()
          if (c.operation || c.reviewing || c.prompt || c.acknowledged || c.page !== "verified") return Qt.quit()
          root.scanRecovery(true, {[c.device]:root.receipt})
          c.rehearse()
          return
        }
        c.cancelReview()
        c.testInstall()
        break
      case 26:
        if (c.page !== "reviewInstall" || !c.upgrade || c.acknowledged) return Qt.quit()
        c.acknowledged = true
        const originalDevice = c.device
        c.device = "f".repeat(32)
        c.confirm()
        if (c.operation || c.targetMatches) return Qt.quit()
        c.device = originalDevice
        c.confirm()
        if (c.operation || c.acknowledged || c.targetMatches) return Qt.quit()
        root.scanRecovery(true)
        c.rehearse()
        root.step = 51
        return
      case 51:
        c.testInstall()
        break
      case 52:
        if (c.page !== "reviewInstall" || c.acknowledged) return Qt.quit()
        c.acknowledged = true
        c.confirm()
        root.step = 27
        return
      case 27:
        if (c.page !== "installed") return
        if (c.upgrade || c.firmware !== Protocol.omaVersion || !c.synced) return Qt.quit()
        c.dismiss()
        break
      case 28:
        if (!c.dashboard) return
        c.maintain()
        c.check()
        root.step = 41
        return
      case 41:
        if (!c.dashboard || !c.reinstall || c.upgrade) return Qt.quit()
        c.maintain()
        c.rehearse()
        break
      case 42:
        c.testInstall()
        break
      case 43:
        if (c.page !== "reviewInstall" || !c.reinstall || c.acknowledged) return Qt.quit()
        c.confirm()
        if (c.operation || c.page !== "reviewInstall") return Qt.quit()
        c.acknowledged = true
        c.confirm()
        break
      case 44:
        if (c.page !== "installed") return
        if (!c.synced) return Qt.quit()
        c.dismiss()
        break
      case 45:
        if (!c.dashboard) return
        c.maintain()
        c.review(c.recoverable[0])
        if (c.operation !== "rehearse" || c.reviewing) return Qt.quit()
        root.step = 53
        return
      case 53:
        root.step = 28
        if (!c.resume || c.acknowledged || c.page !== "review" || c.firmware) return Qt.quit()
        c.acknowledged = true
        c.confirm()
        break
      case 29:
        if (c.page !== "restored") return
        if (c.custom || !c.stock || c.recoveryKey !== root.receipt || Protocol.firmwareName(c.firmware, c.stock) !== "VibeTV " + root.stock) return Qt.quit()
        c.dismiss()
        break
      case 30:
        if (c.page !== "device" || c.recoverable.length || c.savedId) return
        console.log("PASS:", root.stock, "keyboard, stable scan controls, presence, hotplug, verification, private recovery preparation, rehearsal, confirmation, progress, reattach, failure, install, saved dashboard, offline, port selection, sync, Wi-Fi pairing, live brightness, retry, theme, upgrade and recovery")
        Qt.quit()
      }
      root.step++
    }
  }
}
