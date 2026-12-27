// Exercise startup, preview, settings and Wi-Fi status with synthetic replies.
#include <QApplication>
#include <QFile>
#include <QTimer>
#include <QWebEngineView>
#include <cstdio>

QByteArray read(const char* path) {
    QFile file(path);
    if (!file.open(QFile::ReadOnly)) qFatal("Cannot open %s", path);
    return file.readAll();
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QWebEngineView view;
    view.resize(320, 568);
    auto page = read("firmware/web/index.html");
    page.replace("<script src=\"../../plugin/Themes.js\"></script>",
                 "<script>" + read("plugin/Themes.js") + R"JS(
let hellos = 0;
window.fetch = async (path, options) => {
  if (path === '/api/v1/info') return Response.json({continue:false});
  if (path !== '/api/v1/remote' || JSON.parse(options.body).op !== 'hello') throw Error('unexpected request');
  if (++hellos > 1) return new Response(null, {status:401});
  return new Promise((resolve, reject) => {
    options.signal.addEventListener('abort', () => reject(Error('offline')));
    setTimeout(() => window.dispatchEvent(new Event('offline')), 50);
  });
};
</script>)JS");
    page.replace("</body>", R"JS(<script>
async function checkRemote() {
  const status = {
    colors:'1a1b26a9b1d6c0caf57aa2f7f7768e', follow:true, font:2, fontOverride:-1,
    clock:0, hour12:false, clockSet:true, brightness:50, wifiSaved:true,
    workspace:2, available:15, layouts:[0,0,0,0], intervals:[0,0,0,0], resumeIntervals:[5,5,5,5],
    mode:0, workspaceSeconds:10, rotation:0, visible:[7,3,7,3], duo:false,
    viewToken:1, viewCount:2, viewIndex:2, viewKind:0, power:true, preview:true, pairing:0,
    setup:false, locked:false, lockFollow:true, saveFailed:false
  };
  const title = 'W'.repeat(48);
  const pixels = Uint8Array.from({length:720}, (_,i)=>i%3 ? 0 : 240);
  let frame, controlsTop, authorized = true;
  window.fetch = async (path,options) => {
    if (path === '/api/v1/info') return Response.json({continue:false});
    switch (JSON.parse(options.body).op) {
      case 'hello': return authorized ? Response.json(status) : new Response(null,{status:401});
      case 'preview': return new Response(pixels,{headers:{'Content-Type':'application/octet-stream',
        'X-Workspace':frame,'X-Page':status.viewIndex,'X-View-Token':status.viewToken}});
      case 'titles': return Response.json({titles:['First',title]});
      default: throw Error('unexpected request');
    }
  };
  const check = (ok,reason) => { if (!ok) throw Error(reason); };
  async function display(workspace,kind,target=workspace) {
    frame = target;
    Object.assign(status,{workspace,viewKind:kind});
    await send('hello');
    while (pending) await new Promise(requestAnimationFrame);
    check(!!$('preview').offsetWidth === status.preview,'preview visibility');
    check(!/Open-Meteo|CC BY 4\.0/i.test(document.body.innerText),'unexpected preview caption');
    if (status.preview) {
      controlsTop ??= $('numbers').offsetTop;
      check($('numbers').offsetTop === controlsTop,'controls moved during rotation');
    }
    check(document.documentElement.scrollWidth <= document.documentElement.clientWidth,'horizontal scrolling');
  }
  await display(2,0);
  picker.focus();
  check(document.activeElement === picker && $('viewTitle').textContent === title,'long picker selection');
  picker.blur();
  check($('activeFont').textContent === 'Desk Mono' && groups.font[2].textContent === 'Desk Mono','font labels');
  await display(4,1);
  await display(1,2);
  await display(1,0);
  await display(1,0,4); // The TV rotated after the status poll.
  status.preview = false;
  await display(4,1);

  const descriptions = ['activeTheme','activeFont','activeClock','activeLock'];
  const checkDescriptions = () => check(descriptions.every(id=>$(id).offsetHeight && $(id).textContent),'settings sublines');
  $('gear').click();
  checkDescriptions();
  Object.assign(status,{follow:false,fontOverride:2,clock:24,lockFollow:false});
  await send('hello');
  checkDescriptions();
  $('configure').click();
  for (const button of groups.target) {
    button.click();
    const rows = [...$('choices').children].filter(row=>!row.hidden);
    check(rows.length && rows.every(row=>row.querySelector('small')?.offsetHeight),'workspace sublines');
  }
  $('close').click();
  $('access').click();

  const wifi = $('wifi');
  check(wifi.textContent === 'Saved','legacy saved Wi-Fi status');
  status.wifiSaved = false;
  await send('hello');
  check(wifi.textContent === 'Not saved','legacy unsaved Wi-Fi status');
  status.wifiSaved = true;
  const toHex = text => Array.from(new TextEncoder().encode(text),b=>b.toString(16).padStart(2,'0')).join('');
  const network = '<b>Café 📶</b>';
  const ssidHex = toHex('\u202e\u2066'+network+'\u0085\u0000\u007f');
  for (const [value,name] of [[ssidHex,network],['61','a'],['61'.repeat(32),'a'.repeat(32)]]) {
    status.ssidHex = value;
    await send('hello');
    check(wifi.textContent === name && !wifi.childElementCount,'Wi-Fi name must be plain text');
    check(document.documentElement.scrollWidth <= document.documentElement.clientWidth,'Wi-Fi name overflow');
  }
  for (const bad of [null,12,'','a','6A','6g','61\n','61'.repeat(33),'ff','e282','0020']) {
    status.ssidHex = bad;
    await send('hello');
    check(wifi.textContent === 'Saved' && $('retry').hidden,'malformed Wi-Fi name fallback');
  }
  Object.assign(status,{ssidHex,setup:true});
  await send('hello');
  check(page === 'network' && wifi.textContent === 'Saved','Wi-Fi name withheld in setup');
  Object.assign(status,{setup:false,session:true});
  await send('hello');
  $('gear').click();
  $('access').click();
  check(wifi.textContent === 'Saved' && $('change').hidden,'temporary access cannot see name or change Wi-Fi');
  status.session = false;
  await send('hello');
  check(wifi.textContent === network,'paired browser regained Wi-Fi name');
  authorized = false;
  await send('hello');
  check(page === 'pair' && !wifi.textContent,'Wi-Fi name cleared on lost access');
}
setTimeout(() => {
  if (hellos === 1 && !$('retry').hidden && !$('retry').disabled) $('retry').click();
  if (hellos === 2) setTimeout(async () => {
    if (page !== 'pair') return;
    document.title = 'recovered';
    try { await checkRemote(); document.title = 'checked'; }
    catch (error) { document.title = 'FAIL: '+error; }
  }, 100);
}, 6700);
</script></body>)JS");
    QObject::connect(&view, &QWebEngineView::titleChanged, [&](const QString& title) {
        if (title == "recovered") {
            puts("PASS: offline during initial hello, retry and reach pairing");
        } else if (title == "checked") {
            puts("PASS: preview controls, settings and workspace sublines, and Wi-Fi status privacy and fallback");
            app.quit();
        } else if (title.startsWith("FAIL:")) {
            fprintf(stderr, "%s\n", title.toUtf8().constData());
            app.exit(1);
        }
    });
    QTimer::singleShot(12000, &app, [&] { app.exit(1); });
    view.show();
    view.setHtml(QString::fromUtf8(page));
    return app.exec();
}
