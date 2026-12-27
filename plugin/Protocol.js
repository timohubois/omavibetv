// Only these values may cross from helper output into the UI or an argument.
function port(s) { return typeof s === 'string' && /^\/dev\/ttyUSB[0-9]{1,5}$/.test(s) }
function id(s) { return typeof s === 'string' && /^[a-f0-9]{32}$/.test(s) }
function scan(e) {
  return e.event === 'complete' && typeof e.usbRestore === 'boolean' && typeof e.usbInstall === 'boolean'
    && (!e.usbInstall || e.usbRestore)
    && Array.isArray(e.candidates) && e.candidates.length <= 32 && e.candidates.every(port)
    && (e.usbAccess === undefined || (e.usbAccess !== null && typeof e.usbAccess === 'object'
        && !Array.isArray(e.usbAccess) && Object.keys(e.usbAccess).every(p => e.candidates.includes(p)
          && typeof e.usbAccess[p] === 'string' && /^[1-9][0-9]{0,19}$/.test(e.usbAccess[p]))))
    && Array.isArray(e.pending) && e.pending.length <= 32 && e.pending.every(id)
    && Array.isArray(e.recoverable) && e.recoverable.length <= 32 && e.recoverable.every(id)
    && recoveryScan(e)
}
function recoveryScan(e) {
  const keys = e.recoveryKeys, receipts = e.recoveryByDevice
  if (!e.usbRestore && keys === undefined && receipts === undefined)
    return e.recoveryReady === undefined || e.recoveryReady === false
  return Array.isArray(keys) && keys.length <= 256
    && keys.every((key, i) => recoveryVersion(key) && keys.indexOf(key) === i)
    && e.recoveryReady === (keys.length > 0)
    && receipts !== null && typeof receipts === 'object' && !Array.isArray(receipts)
    && Object.keys(receipts).every(d => id(d) && (e.pending.includes(d) || e.recoverable.includes(d))
      && recoveryVersion(receipts[d], d))
}
const legacyVersion = '0.1.0-dev'
const volatileVersion = '0.2.0-dev'
const savedVersion = '0.3.0-dev'
const workspaceVersion = '0.4.0-dev'
const remoteVersion = '0.5.0-dev'
const agentsVersion = '0.6.0-dev'
const directVersion = '0.7.0-dev'
const viewsVersion = '0.8.0-dev'
const followVersion = '0.8.1-dev'
const unifiedVersion = '0.8.2-dev'
const urgentVersion = '0.8.3-dev'
const feedbackVersion = '0.8.4-dev'
const sessionVersion = '0.8.5-dev'
const tabsVersion = '0.8.6-dev'
const adaptiveVersion = '0.8.7-dev'
const flowVersion = '0.8.8-dev'
const factsVersion = '0.8.9-dev'
const modesVersion = '0.9.0-dev'
const modesPatchVersion = '0.9.1-dev'
const polishVersion = '0.9.2-dev'
const fixedVersion = '0.9.3-dev'
const durableVersion = '0.9.4-dev'
const previousVersion = '0.9.5-dev'
const omaVersion = '1.0.0'
function keepsSettings(version) { return version === savedVersion || version === workspaceVersion || version === remoteVersion || version === agentsVersion || version === directVersion || version === viewsVersion || version === followVersion || version === unifiedVersion || version === urgentVersion || version === feedbackVersion || version === sessionVersion || version === tabsVersion || version === adaptiveVersion || version === flowVersion || version === factsVersion || version === modesVersion || version === modesPatchVersion || version === polishVersion || version === fixedVersion || version === durableVersion || version === previousVersion }
function upgradeable(version) { return version === legacyVersion || version === volatileVersion || keepsSettings(version) }
function custom(version) { return upgradeable(version) || version === omaVersion }
function privateIp(ip) {
  return typeof ip === 'string' && /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(ip)
    && ip.split('.').length === 4 && ip.split('.').every(x => /^(0|[1-9]\d{0,2})$/.test(x) && Number(x) <= 255)
}
function supportsModes(version) { return version === modesVersion || version === modesPatchVersion || version === polishVersion || version === fixedVersion || version === durableVersion || version === previousVersion || version === omaVersion }
function supportsLock(version) { return version === flowVersion || version === factsVersion || supportsModes(version) }
// SSIDs are 1–32 bytes, not necessarily UTF-8. Never interpret them as
// markup or allow direction overrides and line breaks in a setting label.
function networkName(hex) {
  if (typeof hex !== "string" || !/^(?:[0-9a-f]{2}){1,32}$/.test(hex)) return ""
  try {
    const name = decodeURIComponent(hex.replace(/../g, "%$&")).replace(/[\x00-\x1f\x7f-\x9f\u061c\u200e\u200f\u2028-\u202e\u2066-\u2069]/g, "")
    return name.trim() ? name : ""
  } catch (_) { return "" }
}
function network(e, target) {
  function four(values, valid) {
    return Array.isArray(values) && values.length === 4 && values.every(valid)
  }
  return !!e && e.event === 'complete' && id(target) && e.device === target && brightness(e.brightness)
    && privateIp(e.ip) && (e.firmware === undefined || e.firmware === adaptiveVersion || supportsLock(e.firmware))
    && (!supportsLock(e.firmware) || ['lockFollow','locked','saveFailed','resumeIntervals'].every(k => e[k] !== undefined))
    && (e.workspace === undefined || [1,2,3,4].includes(e.workspace))
    && ((e.agentPage === undefined && e.agentPages === undefined)
        || (Number.isInteger(e.agentPage) && Number.isInteger(e.agentPages) && e.agentPages <= 32
           && e.agentPage >= (e.agentPages ? 1 : 0) && e.agentPage <= e.agentPages))
    && (e.available === undefined || (Number.isInteger(e.available) && e.available <= 15 && e.available > 0 && (e.available & 1) === 1))
    && (e.layouts === undefined || four(e.layouts, n => [0,1,2].includes(n)))
    && (e.intervals === undefined || four(e.intervals, n => [0,5,10,15,30].includes(n)))
    && (e.resumeIntervals === undefined || four(e.resumeIntervals, n => [5,10,15,30].includes(n)))
    && (e.visible === undefined || four(e.visible, (n, i) => Number.isInteger(n) && n > 0 && n <= (i % 2 ? 3 : 7)))
    && ((e.viewIndex === undefined && e.viewCount === undefined)
        || (Number.isInteger(e.viewIndex) && Number.isInteger(e.viewCount) && e.viewIndex >= 1
            && e.viewIndex <= e.viewCount && e.viewCount <= 128))
    && (e.viewKind === undefined || (Number.isInteger(e.viewKind) && e.viewKind >= 0 && e.viewKind <= (e.workspace % 2 ? 2 : 1)))
    && (e.rotation === undefined || [0,5,10,30,60].includes(e.rotation))
    && (!supportsModes(e.firmware) || ([0,1,2].includes(e.mode) && [5,10,30,60].includes(e.workspaceSeconds)
        && Number.isInteger(e.viewToken) && e.viewToken >= 1 && e.viewToken <= 2147483647
        && e.rotation === (e.mode === 2 ? e.workspaceSeconds : 0)))
    && (e.clock === undefined || [0,12,24].includes(e.clock))
    && (e.fontOverride === undefined || [-1,0,1,2].includes(e.fontOverride))
    && (e.pairing === undefined || (Number.isInteger(e.pairing) && e.pairing >= 0 && e.pairing <= 3600))
    && (e.webRequest === undefined || e.webRequest === 0 || (Number.isInteger(e.webRequest) && e.webRequest >= 100000 && e.webRequest <= 999999))
    && (e.ssidHex === undefined || (typeof e.ssidHex === "string" && /^(?:[0-9a-f]{2}){1,32}$/.test(e.ssidHex)))
    && (e.signal === undefined || [0,1,2,3,4].includes(e.signal))
    && (e.font === undefined || [0,1,2].includes(e.font))
    && (e.colors === undefined || (typeof e.colors === 'string' && /^[a-fA-F0-9]{24}([a-fA-F0-9]{6})?$/.test(e.colors)))
    && ['power','follow','lockFollow','locked','saveFailed','phone','desktop','pairDesktop','hour12','clockSet','duo','preview','setup','webSession','sessionPreview'].every(k => e[k] === undefined || typeof e[k] === 'boolean')
}
function session(e, target) {
  return network(e, target) && typeof e.token === 'string' && /^[a-f0-9]{64}$/.test(e.token)
}
// Only existing receipts and pre-update jobs can select version-only archives.
function legacyKey(key) { return key === '1.0.50' || key === '1.0.58' }
function stockVersion(s) {
  return typeof s === 'string' && /^[A-Za-z0-9][A-Za-z0-9._+-]{0,31}$/.test(s) && /[0-9]/.test(s) && !s.includes('..')
}
function recoveryVersion(key, target) {
  if (legacyKey(key)) return key
  if (typeof key !== 'string') return ''
  const match = /^([a-f0-9]{32})-[a-f0-9]{64}-(.+)$/.exec(key)
  return match && (target === undefined || match[1] === target) && stockVersion(match[2]) ? match[2] : ''
}
function firmwareName(version, stock = false) {
  if (stock) return stockVersion(version) ? 'VibeTV ' + version : ''
  return custom(version) ? 'OmaVibeTV ' + version : ''
}
function brightness(n) { return Number.isInteger(n) && n >= 5 && n <= 100 }
const omaSha256 = 'e6a7be5289674969aa9f839f588c7b05fc0b9d1fc139d970acb79633339a95c3'
function customImage(e) {
  return (e.firmware === omaVersion && (e.applicationSha256 === omaSha256
    || e.applicationSha256 === '3aa010837ac2d1620295a79d6db8a5059db016beaad1b1e6f1f32ffc1bb1c22f'
    || e.applicationSha256 === '3368f85709b938d17ccce6ca04117e03281790ff6018f9a6a4c5f5709638e99b'
    || e.applicationSha256 === '281a3eb0c6367b8768d31ad7db2d3527452d3a4107ba257f8e407ec16ffd71b5'
    || e.applicationSha256 === '2b17981d7109acaebef6ff8517cdb1b063156fea56ef4f0dd4027d1c3baa2551'
    || e.applicationSha256 === 'a07f3b0115a8d7a9b1dc38b60ab91a9dd5f685f2248859952af8628a3e63a5b9'
    || e.applicationSha256 === '5dd0b7354ed316c0edac91bcd0e0591ba8b311d385ce06eba34433678e3cf348'))
    || (e.firmware === previousVersion && e.applicationSha256 === 'e866bc83737dc6e8dbba9483095b32da810b7f181562c3e8fbfdce78ede21b66')
    || (e.firmware === durableVersion && e.applicationSha256 === '1d6f3f74092511d9bfeddbc36651260213671fae99e96ae963f7a7add784a231')
    || (e.firmware === fixedVersion && e.applicationSha256 === 'ea29a0bf5b516bf09d4a05876295bc8cd267fbe0a34e3678e6ecf1420bd95a99')
    || (e.firmware === polishVersion && e.applicationSha256 === '906fb3a849f2d7821a877045fb4c2a3eb28bb138dcb46b14bd931d28acec485f')
    || (e.firmware === modesPatchVersion && e.applicationSha256 === '8dbe7b05acc32464a8652a1a702e541ada83f9191461a74cb53e039833a6c836')
    || (e.firmware === modesVersion && e.applicationSha256 === '6d4a4037ef3b5938775ad8af5365b470283bdfe4093c5565a4f2405d14f00a71')
    || (e.firmware === factsVersion && e.applicationSha256 === '996e391a13aa620b776e174e634298c349112d2f12cf2eaf9ffdbe43f3a6449b')
    || (e.firmware === flowVersion && e.applicationSha256 === 'c4a21a9baa9d6098c12d3b6b3b670dcd4f6df4f4712c59903603727c6ad92ee2')
    || (e.firmware === adaptiveVersion && e.applicationSha256 === '6ff3857dac5c5c94ee9d65b26d05acdac0ea31b210d59b8c1cc5aa024c1cefa7')
    || (e.firmware === tabsVersion && e.applicationSha256 === '7acf03ed3f6bbd720f40c489f91c653a19316c01792fdcb841c2455f88376296')
    || (e.firmware === sessionVersion && e.applicationSha256 === '1bc0a4c9313e5f9066e48d9e7786020e7b9e11208d6c11afd9a26cb01bb1a7f8')
    || (e.firmware === feedbackVersion && e.applicationSha256 === 'd81a2bad82720c5844f0e31a35f7289f0efec075833b3f35deb862032c70dc6d')
    || (e.firmware === urgentVersion && e.applicationSha256 === '7491f4500dd52bb1f934477bb1212b7993d080e7d481fd70300763d99d4761ec')
    || (e.firmware === unifiedVersion && e.applicationSha256 === 'e6ef0db56df81c076c6de77f1c1410f398c783197ac97d46c121fa1992e5be1b')
    || (e.firmware === followVersion && e.applicationSha256 === '86e210c050eaed36c0855a0990a1e7b338bec6cb04d2a65a3fa0181d1b57ed35')
    || (e.firmware === viewsVersion && e.applicationSha256 === 'f82bc40d32c9ffe945a4243a32ffe606e93d0e23373f1887d0f35cd49b6d962c')
    || (e.firmware === directVersion && e.applicationSha256 === 'ad9a8fa5020bdd81e1397921971c199a22834f08c7947b5d650440f7ba3fa5cb')
    || (e.firmware === agentsVersion && e.applicationSha256 === 'ef2e96385bdf1a5326b82e6282c1431418b624d7d5f5a3e4d470d840bf84dc06')
    || (e.firmware === remoteVersion && e.applicationSha256 === 'fb80e90dc60722aa12bf23ad153dd245bf809a50f61002f1904fcdca0e81c3ff')
    || (e.firmware === workspaceVersion && e.applicationSha256 === '0d4c55a65eef6b26965e276c4e804946c7a6a1493d0968a15b25ec1784bd4713')
    || (e.firmware === savedVersion && e.applicationSha256 === 'd08e276ddd0fccfd00d1f31014795324987ed0a11fc81c499332dee25ddb53a6')
    || (e.firmware === volatileVersion && e.applicationSha256 === 'b423e8f3babf61a8a3e78cf0ca93324d00ed5e5f058a33056ab8f9b267ce7e33')
    || (e.firmware === legacyVersion && e.applicationSha256 === '7cb9b427ac37e4f2b4484769810611558dd82d23e5ee1de6e9f69f387e475660')
}
function device(e) {
  if (e.event !== 'complete' || !id(e.device) || e.flashBytes !== 4194304
      || e.board !== 'esp8266-smalltv-st7789') return ''
  if (e.stock === true) {
    return e.product !== 'omavibetv' && stockVersion(e.firmware)
      && typeof e.applicationSha256 === 'string' && /^[a-f0-9]{64}$/.test(e.applicationSha256)
      && e.recoveryKey === [e.device, e.applicationSha256, e.firmware].join('-') ? 'stock' : ''
  }
  if (e.stock !== undefined || e.recoveryKey !== undefined) return ''
  if (customImage(e) && e.product === 'omavibetv' && typeof e.synced === 'boolean'
      && Number.isInteger(e.freeHeap) && e.freeHeap >= 0 && e.freeHeap <= 98304) return 'oma'
  return ''
}
function prepared(e, target, key) {
  const version = recoveryVersion(key, target)
  return e.event === 'complete' && e.operation === 'prepare' && id(target) && e.device === target
    && !!version && !legacyKey(key) && e.recoveryKey === key && e.firmware === version && e.recoveryReady === true
}
function verified(e, simulated, install, key, legacyJob = false) {
  const version = recoveryVersion(key, e.device)
  if (!version || e.event !== 'complete' || e.simulated !== simulated || e.verifiedBytes !== 4194304) return false
  if (e.recoveryKey !== key && !(legacyJob && legacyKey(key) && e.recoveryKey === undefined)) return false
  if (e.recoveryVersion !== undefined && e.recoveryVersion !== version) return false
  if (install) return e.firmware === omaVersion && e.applicationSha256 === omaSha256 && (simulated
    ? e.operation === 'simulate-install' && e.recovered === version
    : ['install', 'upgrade', 'reinstall'].includes(e.operation) && typeof e.synced === 'boolean')
  return e.firmware === version && (simulated ? e.operation === 'simulate-restore'
    : ['restore', 'resume-restore'].includes(e.operation))
}
function errorCode(e) {
  return e && e.event === 'error' && typeof e.code === 'string' && /^[a-z_]{1,48}$/.test(e.code)
    ? e.code : 'unexpected_failure'
}
var phases = ['erase', 'filesystem', 'application', 'verify_before_bootloader', 'bootloader', 'verify_final']
function progress(e) {
  return e.event === 'restore' && phases.includes(e.phase) && Number.isInteger(e.bytes)
    && Number.isInteger(e.total) && e.total > 0 && e.total <= 4194304 && e.bytes >= 0 && e.bytes <= e.total
}
function job(events) {
  const first = events[0], status = events[events.length - 1]
  if (first.event !== 'job' || typeof first.id !== 'string' || !/^[a-f0-9-]{36}$/.test(first.id)
      || !id(first.device) || !['install', 'upgrade', 'reinstall', 'restore', 'resume-restore'].includes(first.operation)
      || status.event !== 'status' || typeof status.active !== 'boolean') return null
  const install = ['install', 'upgrade', 'reinstall'].includes(first.operation)
  const legacy = first.recoveryKey === undefined && legacyKey(first.recoveryVersion)
  const key = legacy ? first.recoveryVersion : first.recoveryKey
  if (!recoveryVersion(key, first.device) || (!legacy && first.operation === 'install' && legacyKey(key))) return null
  const result = { id: first.id, recoveryKey: key, page: install ? 'installing' : 'restoring', error: '', step: null, synced: false, firmware: '' }
  for (const e of events) if (progress(e)) result.step = e
  if (!status.active) {
    const exit = events[events.length - 2], last = events[events.length - 3]
    if (exit.event === 'exit' && exit.code === 0 && last && last.device === first.device
        && last.operation === first.operation && verified(last, false, install, key, legacy)) {
      result.page = install ? 'installed' : 'restored'
      result.firmware = last.firmware
      result.synced = install && last.synced
    } else {
      result.page = 'failed'
      result.error = exit.event === 'exit' ? errorCode(last) : 'interrupted'
    }
  }
  return result
}
