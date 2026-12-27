// Run with: node helper/tests/agents-native.mjs path/to/telemetry-test
// Execute just the installed panel's data functions on the C++ test's
// synthetic records. No QML engine, desktop services, collectors or live files.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { readFileSync } from 'node:fs'
import { runInNewContext } from 'node:vm'

process.env.TZ = 'UTC'
const source = name => readFileSync(`/usr/share/omarchy/shell/plugins/agents/${name}.qml`, 'utf8')
const main = source('Main'), panel = source('Panel')
function extract(qml, pattern) {
  const match = qml.match(new RegExp(`^  ${pattern}`, 'm'))
  assert.ok(match, `Native API changed: ${pattern}`)
  return match[1]
}
const functions = (qml, names) => names.split(/\s+/).map(name =>
  extract(qml, `(function ${name}\\([^\\n]*\\) \\{[\\s\\S]*?^  \\})`)).join('\n')
const block = (qml, name) => extract(qml, `(?:readonly )?property var ${name}: (\\{[\\s\\S]*?^  \\})`)
const expression = name => extract(main, `readonly property var ${name}: (.+)`)
const native = `
  ${functions(main, `applyAgentListing providerEnabled providerHasData providerHasSubscription displayProvider balanceValue
    spendValue syncedStatsFor parseSyncEnabled syncConfigured numberValue lineId orderedProviders accountLines
    localModelAdded aggregateSnapshots safeDeviceId recentDateStrings dateString emptyTokenBucket combineNumber
    combineObjectNumbers formatTokenCount modelWordCase friendlyModelName`)}
  ${functions(panel, `buildLocalModelLines windowIsLong windowSpanMs windowTitle limitWindow limitWindows
    scopedPart displayWindows resetMsFor`)}
  const nowMs = 1735732800000, root = { nowMs }, dataRevision = 0, syncRevision = 0
  const settings = Object.values(shell.bar?.layout || {}).flat().find(w => w.id === 'omarchy.agents') || {}
  root.syncEnabled = parseSyncEnabled(settings.syncMode ?? settings.syncEnabled)
  root.syncDir = settings.syncDir
  let agentIds = []
  applyAgentListing(Object.keys(usageFiles).join('\\n'))
  const agents = agentIds.map(id => ({record: usageFiles[id + '.json']}))
  const aggregateData = aggregateSnapshots(Object.keys(snapshots).filter(k => !k.startsWith('.')).map(k => snapshots[k]))
  const providerOrder = Array.isArray(order) ? order : []
  const enabledProviders = (() => ${block(main, 'enabledProviders')})()
  const subscribedProviders = ${expression('subscribedProviders')}
  const localModelLines = buildLocalModelLines(local['status.json']?.models || {}, [],
    local['network.json']?.models || {}, local['list.json'] || [])
  const addedLocalModels = Array.isArray(added) ? added : []
  const localDefaultTarget = pin && (pin.includes('/') || local['status.json']?.models?.[pin]) ? pin : local['status.json']?.last
  const lines = ${expression('panelProviders')}
  // Retain the phrase keys and values before translation and date localization.
  const translate = key => ({arg: value => [key, value]})
  const I18n = {t: translate, tn: translate, formatNumber: (n, digits) => n.toFixed(digits || 0)}
  const Commons = {I18n}, dayName = date => date
  const usage = {enabledProviders, dataRevision, formatTokenCount, friendlyModelName}
  const phrases = (() => ${block(panel, 'summaryPhrases')})()
  JSON.stringify({phrases, lines: lines.map(p => ({...p, windows: displayWindows(p).map(w =>
    ({...w, seconds: resetMsFor(w) / 1000}))}))})
`

// Pin recentDateStrings() to the same simulated clock as telemetry.cpp.
class Clock extends Date {
  constructor(...args) { super(...(args.length ? args : [1735732800000])) }
  static now() { return 1735732800000 }
}
// Do not round a window into the native alarm range prematurely.
const left = w => 100 - Math.min(w.percent < 0.9 ? 89 : 100, Math.round(w.percent * 100))
const phrases = {
  'agents.tokensThisWeek': 'Week', 'agents.tokensToday': 'Today'
}
const tests = execFileSync(process.argv[2], ['--agents-native'], {encoding: 'utf8'}).trim().split('\n')
for (const test of tests) {
  const {usage: usageFiles, cards, scenario, ...files} = JSON.parse(test)
  const expected = JSON.parse(runInNewContext(native, {...files, usageFiles, Date: Clock}))
  const actual = [], summary = []
  for (const card of cards) {
    const [id, name, note, ...fields] = card.split('|')
    assert.equal(fields.length, 2, scenario)
    const rows = fields.filter(Boolean)
    if (id === 'summary') { summary.push(...rows); continue }
    if (actual.at(-1)?.name === name) actual.at(-1).rows.push(...rows)
    else actual.push({id, name, note, rows})
  }
  // TV pages are the subscription subset of the native panel.
  expected.lines = expected.lines.filter(p => !p.localModel &&
    (p.windows.length || p.tierLabel || p.balance || (!p.spend && p.usageStatusText)))
  assert.equal(actual.length, expected.lines.length, scenario)
  expected.lines.forEach((p, i) => {
    const {id, name, note, rows} = actual[i]
    // Custom provider IDs and account labels are deliberately not transmitted.
    assert.equal(id, ['internal', 'host-secret'].includes(p.providerId) ? 'agent' : p.providerId, scenario)
    if (p.account) {
      const ordinal = Object.values(usageFiles).find(r => r.id === id).accounts.findIndex(a => a.id === p.account.id) + 1
      assert.ok(name.endsWith(`#${ordinal}${p.account.active ? '*' : ''}`), scenario)
    }
    assert.equal(note === 'Stale', p.limitsStale === true, scenario)
    const meters = rows.filter(row => row.includes(',')).map(row => row.split(','))
    assert.equal(meters.length, p.windows.length, scenario)
    p.windows.forEach((w, j) => {
      const [label, ...numbers] = meters[j]
      if (['Weekly', 'Session', 'Monthly'].includes(w.title)) assert.equal(label, w.title, scenario)
      const values = [left(w), w.seconds > 0 && w.seconds <= 2147483647 ? w.seconds : -1]
      if (w.scoped.length) values.push(left(w.scoped[0]))
      assert.deepEqual(numbers.map(Number), values, scenario)
    })
    const balance = rows.find(r => r.startsWith('Balance '))
    assert.equal(!!balance, !!p.balance, scenario)
    assert.ok(!rows.some(r => /^(Month spent|30d spent|Cap|UTC day|Last day) /.test(r)), scenario)
    if (balance) assert.ok(balance.endsWith(p.balance.remaining.toFixed(2)), scenario)
    if (p.tierLabel && /^[a-z ]+$/i.test(p.tierLabel)) {
      const plan = p.tierLabel[0].toUpperCase() + p.tierLabel.slice(1)
      assert.ok(note === plan || rows.includes('Plan ' + plan), scenario)
    }
  })
  assert.deepEqual(summary, expected.phrases.filter(([key]) => Object.hasOwn(phrases, key))
    .map(([key, value]) => `${phrases[key]} ${value} token${value === '1' ? '' : 's'}`), scenario)
}
console.log(`Matched installed Omarchy Agents panel in ${tests.length} synthetic scenarios`)
