import QtQuick
import Quickshell.Io
import "Protocol.js" as Protocol

// The encrypted file itself records opt-in. Only startup may recall a token;
// opening Settings checks availability without reading credentials.
Item {
  id: root
  required property string script
  property bool stateReady: false
  property bool unreadable: false
  readonly property bool saved: !!device || unreadable
  property bool available: false
  property string device: ""
  property string operation: ""
  property string failure: ""
  signal restored(var session)

  Component.onCompleted: run(["startup"])
  function check() {
    if (saved || operation) return
    // A failed opt-in belongs to the attempt, not the next Settings visit.
    if (failure === "secret_save_failed") failure = ""
    available = false
    run(["vault-status"])
  }
  function remember(id, ip, token) {
    if (!available || saved || operation || !Protocol.id(id) || !Protocol.privateIp(ip) || !/^[a-f0-9]{64}$/.test(token)) return
    run(["remember", id, ip, "--confirm-save"], token)
  }
  function recallFailed() {
    unreadable = true
    failure = "secret_recall_failed"
  }
  function forget() {
    if (saved && !operation) run(["forget-token"])
  }
  function run(args, secret = "") {
    if (operation) return
    operation = args[0]
    if (operation !== "vault-status") failure = ""
    proc.secret = secret
    proc.result = null
    proc.command = ["/usr/bin/bash", script].concat(args)
    proc.stdinEnabled = !!secret
    proc.running = true
  }
  Process {
    id: proc
    property string secret: ""
    property var result: null
    onStarted: {
      if (secret) write(secret + "\n")
      secret = ""
      stdinEnabled = false
    }
    stdout: SplitParser {
      onRead: function(line) {
        if (!line) return
        try { proc.result = line.length <= 1024 ? JSON.parse(line) : null }
        catch (_) { proc.result = null }
      }
    }
    onExited: function(code, status) {
      const op = root.operation, e = result
      root.operation = ""
      result = null
      secret = ""
      const ok = !code && !status && e?.event === "complete"
      if (op === "startup" || op === "vault-status") {
        if (op === "startup") root.stateReady = ok
        root.available = ok && e.available === true
        if (ok && e.saved === true) {
          if (op === "startup") root.run(["recall"])
          else root.recallFailed()
        }
      } else if (op === "recall") {
        if (ok && Protocol.id(e.device) && Protocol.session(e, e.device)) {
          root.device = e.device
          root.restored(e)
        } else root.recallFailed()
      } else if (op === "remember") {
        if (ok && e.device === command[3]) {
          root.device = e.device
        } else {
          root.available = false
          root.failure = "secret_save_failed"
        }
      } else if (op === "forget-token") {
        if (ok) {
          root.available = true
          root.device = ""
          root.unreadable = false
        } else root.failure = "secret_forget_failed"
      }
    }
  }
}
