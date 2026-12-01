// Production-built real integration. Background uploads only; no development panel or copied SDK.
import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { createHash } from 'node:crypto'
import { existsSync } from 'node:fs'
import { mkdtemp, readFile, writeFile } from 'node:fs/promises'
import { createServer } from 'node:http'
import { createRequire } from 'node:module'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..')
const script = fileURLToPath(import.meta.url)
const config = JSON.parse(await readFile(path.join(root, 'tests/fixtures/frontend_observability/production/config.json'), 'utf8'))
const pause = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds))
if (process.platform !== 'win32') throw new Error('Windows Node and managed browser execution are required')
if (!process.argv.includes('--managed')) {
  const child = spawn(process.execPath, [process.env.FRONTEND_BROWSER_SUPERVISOR || 'D:/code/ssx/llysc/server_data/dev_tools/browser/run.mjs', '--cwd', root, '--timeout-ms', '300000', '--verbose', '--', script, '--managed'], { cwd: root, stdio: 'inherit' })
  process.exitCode = await new Promise((resolve, reject) => { child.once('error', reject); child.once('close', code => resolve(code ?? 1)) })
} else {
  const output = await mkdtemp(path.join(root, '.agent_tmp/20261102_frontend_observability_production_'))
  const report = { passed: false, mode: 'production', scope: 'production-built real SDK/shared integration/HTTP/VueRouter; local collector only, not deployed or Go/Nest/CH', checks: [], errors: [], console: [], cases: [], inputs: {}, builds: [] }
  const describe = state => '# Production frontend observability browser verification\n\nDate: ' + new Date().toISOString() + '\n\nRun: node tests/scripts/frontend_observability_browser.mjs (automatically Job Object supervised).\n\nPurpose: actual production-built integration sends background telemetry only; collector failures are silent; no development UI in DOM or assets. Local fixture collectors, no existing databases/production writes.\n\nResult: ' + state + '\n\nEvidence: report.json, browser.log, enabled/disabled artifact manifests. Browser cleanup evidence belongs to parent supervisor state.json.\n'
  await writeFile(path.join(output, 'README.md'), describe('running'))
  const ui = path.join(root, 'server_admin_ui'), sdk = path.join(root, 'packages/frontend_observability'), fixtureRoot = path.join(root, 'tests/fixtures/frontend_observability/production')
  const require = createRequire(path.join(ui, 'package.json')), sdkRequire = createRequire(require.resolve('@llysc/frontend-observability'))
  report.project = config.project
  report.sdkSourceHashes = {}
  for (const [relative, expected] of Object.entries(config.sdkSourceHashes)) {
    const actual = createHash('sha256').update(await readFile(path.join(sdk, relative))).digest('hex')
    assert.equal(actual, expected, 'SDK source differs from validated portable package: ' + relative)
    report.sdkSourceHashes[relative] = actual
  }
  const { build } = await import(pathToFileURL(require.resolve('vite')).href)
  const vue = (await import(pathToFileURL(require.resolve('@vitejs/plugin-vue')).href)).default
  let browser, socket, send, server, browserLog = ''
  const sockets = new Set()
  try {
    const built = new Map()
    for (const enabled of [true, false]) {
      const result = await build({ configFile: false, root: fixtureRoot, mode: 'production', logLevel: 'error',
        define: { 'import.meta.env.VITE_APP_ENV': '""', ['import.meta.env.' + config.enabledVariable]: JSON.stringify(String(enabled)), 'import.meta.env.VITE_FRONTEND_PERFORMANCE_ENDPOINT': '""', 'import.meta.env.VITE_APP_VERSION': '"production-browser-test"' },
        resolve: { alias: { '@llysc/frontend-observability/vue': path.join(sdk, 'src/vue.js'), '@llysc/frontend-observability': path.join(sdk, 'src/index.js'), '@': path.join(ui, 'src'), 'web-vitals/attribution': sdkRequire.resolve('web-vitals/attribution'), 'web-vitals': sdkRequire.resolve('web-vitals'), vue: require.resolve('vue/dist/vue.runtime.esm-bundler.js'), 'vue-router': path.join(path.dirname(require.resolve('vue-router/package.json')), 'dist/vue-router.esm-bundler.js') } },
        plugins: [{ name: 'production-input-fingerprints', enforce: 'pre', configResolved(config) { report.buildFlags = { isProduction: config.isProduction, DEV: config.env.DEV, PROD: config.env.PROD, MODE: config.env.MODE } }, transform(code, id) { const filename = id.split('?')[0]; if (!id.includes('?') && !filename.includes('/node_modules/') && existsSync(filename)) report.inputs[path.relative(root, filename).replaceAll('\\', '/')] = createHash('sha256').update(code).digest('hex'); return null } }, vue()],
        build: { write: false, minify: true, sourcemap: false },
      })
      const assets = (Array.isArray(result) ? result : [result]).flatMap(item => item.output)
      const resources = new Map(assets.map(asset => ['/' + asset.fileName, asset.type === 'chunk' ? asset.code : asset.source]))
      const applicationOutput = assets.filter(asset => asset.type === 'chunk' || /\.(css|html)$/.test(asset.fileName)).map(asset => asset.type === 'chunk' ? asset.code : String(asset.source)).join('\n')
      // The SDK's ignored-component name list can mention the panel without shipping its code.
      const panelMarker = applicationOutput.match(/开发性能诊断|统计 DOM|关闭诊断|perf-diagnostics|data-frontend-diagnostics/)
      if (panelMarker) report.panelCodeEvidence = { assets: assets.map(asset => asset.fileName), marker: panelMarker[0], context: applicationOutput.slice(Math.max(0, panelMarker.index - 150), panelMarker.index + 180) }
      assert.equal(panelMarker?.[0], undefined, 'Production output contains development panel UI code')
      assert.ok(assets.every(asset => !asset.fileName.includes('performance_debug_panel')), 'Production emitted a panel chunk')
      const manifest = assets.map(asset => ({ file: asset.fileName, bytes: Buffer.byteLength(asset.type === 'chunk' ? asset.code : asset.source), sha256: createHash('sha256').update(asset.type === 'chunk' ? asset.code : asset.source).digest('hex') }))
      await writeFile(path.join(output, enabled ? 'enabled_assets.json' : 'disabled_assets.json'), JSON.stringify(manifest, null, 2))
      report.builds.push({ enabled, assets: manifest, panelCodeAbsent: true })
      built.set(enabled, resources)
    }
    const received = [], attempts = [], serverErrors = []
    let activeEnabled = true, collectorFailure = false
    server = createServer((request, response) => {
      void (async () => {
        const pathname = new URL(request.url, 'http://localhost').pathname
        if (pathname === config.apiBase + '/monitor/frontend/events') {
          let body = ''; for await (const chunk of request) { body += chunk; assert.ok(Buffer.byteLength(body) <= 65536) }
          const batch = JSON.parse(body); assert.ok(batch.events.length <= 50)
          attempts.push({ failed: collectorFailure, batch })
          response.setHeader('Content-Type', 'application/json')
          if (collectorFailure) { response.statusCode = 503; response.end(JSON.stringify({ code: 503, msg: 'Fixture collector offline' })); return }
          received.push(batch); response.end(JSON.stringify({ code: 200, data: { accepted: batch.events.length } })); return
        }
        if (pathname === config.apiBase + '/fixture/business') { response.setHeader('Content-Type', 'application/json'); response.end(JSON.stringify({ code: 200, data: 'business succeeded' })); return }
        if (pathname === config.apiBase + '/fixture/business-error') { response.setHeader('Content-Type', 'application/json'); response.end(JSON.stringify({ code: 500, success: false, msg: 'Fixture business rejection' })); return }
        if (pathname === '/favicon.ico') { response.statusCode = 204; response.end(); return }
        const resources = built.get(activeEnabled), content = resources.get(pathname) ?? resources.get('/index.html')
        response.setHeader('Content-Type', pathname.endsWith('.js') ? 'text/javascript' : pathname.endsWith('.css') ? 'text/css' : 'text/html')
        response.setHeader('Cache-Control', 'no-store'); response.end(content)
      })().catch(error => { serverErrors.push(error.stack); response.statusCode = 500; response.end('Fixture error') })
    })
    server.on('connection', connection => { sockets.add(connection); connection.on('close', () => sockets.delete(connection)) })
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
    const profile = await mkdtemp(path.join(output, 'profile-'))
    browser = spawn('C:/Program Files/Google/Chrome/Application/chrome.exe', ['--headless=new', '--disable-background-networking', '--disable-extensions', '--no-first-run', '--do-not-de-elevate', '--remote-debugging-port=0', '--user-data-dir=' + profile], { stdio: ['ignore', 'ignore', 'pipe'] })
    let browserError
    browser.once('error', error => { browserError = error })
    browser.stderr.on('data', chunk => { browserLog = (browserLog + chunk.toString()).slice(-65536) })
    let port
    for (let attempt = 0; attempt < 100; attempt++) {
      if (browserError) throw browserError
      try { port = (await readFile(path.join(profile, 'DevToolsActivePort'), 'utf8')).split(/\r?\n/)[0]; break } catch {}
      if (browser.exitCode !== null) throw new Error('Chrome exited: ' + browser.exitCode)
      await pause(100)
    }
    assert.ok(port)
    const target = await (await fetch(`http://127.0.0.1:${port}/json/new?about:blank`, { method: 'PUT', signal: AbortSignal.timeout(10000) })).json()
    socket = new WebSocket(target.webSocketDebuggerUrl)
    await new Promise((resolve, reject) => { socket.addEventListener('open', resolve, { once: true }); socket.addEventListener('error', reject, { once: true }) })
    let sequence = 0
    const pending = new Map()
    socket.addEventListener('message', ({ data }) => { const event = JSON.parse(data); if (event.id) { const call = pending.get(event.id); if (!call) return; clearTimeout(call.timer); pending.delete(event.id); event.error ? call.reject(new Error(JSON.stringify(event.error))) : call.resolve(event.result) } else if (event.method === 'Runtime.exceptionThrown') report.errors.push(event.params.exceptionDetails); else if (event.method === 'Runtime.consoleAPICalled' && ['warning', 'error'].includes(event.params.type)) report.console.push(event.params) })
    socket.addEventListener('close', () => { for (const call of pending.values()) { clearTimeout(call.timer); call.reject(new Error('CDP closed')) } pending.clear() })
    send = (method, params = {}) => new Promise((resolve, reject) => { const id = ++sequence, timer = setTimeout(() => { pending.delete(id); reject(new Error('CDP timeout: ' + method)) }, 15000); pending.set(id, { resolve, reject, timer }); socket.send(JSON.stringify({ id, method, params })) })
    const evaluate = async expression => { const result = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true }); if (result.exceptionDetails) throw new Error(JSON.stringify(result.exceptionDetails)); return result.result.value }
    const waitFor = async (condition, name) => { const until = Date.now() + 20000; while (Date.now() < until) { if (await condition()) return; await pause(100) } throw new Error('Timed out: ' + name) }
    const check = (name, value) => { assert.ok(value, name); report.checks.push(name) }
    await send('Runtime.enable'); await send('Page.enable'); report.browser = (await send('Browser.getVersion')).product
    await send('Emulation.setDeviceMetricsOverride', { width: 1440, height: 1000, deviceScaleFactor: 1, mobile: false })
    for (const testcase of config.apps.flatMap(app => [{ app, sampled: true, enabled: true }, ...(app === 'admin' ? [] : [{ app, sampled: false, enabled: true }])]).concat([{ app: 'admin', sampled: true, enabled: false }])) {
      activeEnabled = testcase.enabled; collectorFailure = false
      const receivedStart = received.length, attemptsStart = attempts.length
      const url = `http://127.0.0.1:${server.address().port}/initial?app=${testcase.app}&sampled=${testcase.sampled}&enabled=${testcase.enabled}`
      await send('Page.navigate', { url })
      await waitFor(() => evaluate(`location.href===${JSON.stringify(url)} && window.__productionFixture?.ready === true`), 'production fixture readiness')
      const expectedSessionId = await evaluate('__productionFixture.sessionId')
      check(`${JSON.stringify(testcase)} fixture initializes telemetry before dynamic menu registration`, await evaluate('__productionFixture.initialMatchedTemplate === "/:pathMatch(.*)*" && __productionFixture.dynamicRoutesInstalled === true'))
      check(`${JSON.stringify(testcase)} real production flags`, await evaluate('__productionFixture.env.isProd && !__productionFixture.env.isDev && !__productionFixture.isDevelopment'))
      const panelAbsent = () => evaluate('!document.querySelector("[data-frontend-diagnostics],.perf-diagnostics,.perf-panel,.perf-open") && !document.body.textContent.includes("开发性能诊断") && !document.body.textContent.includes("性能诊断")')
      check(`${JSON.stringify(testcase)} no diagnostic root or toggle`, await panelAbsent())
      const profiling = await evaluate('__productionFixture.vueProfiling()')
      check(`${JSON.stringify(testcase)} development profiling hooks are not installed`, profiling.performance === false && profiling.globalMixins === 0)
      const first = await evaluate('__productionFixture.work("production_first")')
      check(`${JSON.stringify(testcase)} business action succeeds`, first.code === 200 && first.counter === 1)
      const events = () => received.slice(receivedStart).flatMap(batch => batch.events)
      if (testcase.enabled && testcase.sampled) {
        await waitFor(() => events().some(event => event.action === 'production_first'), 'first automatic background flush')
        const baselineRows = events().filter(event => event.sampleClass === 'baseline')
        check(`${testcase.app} actual POST baseline sampling rate`, baselineRows.length > 0 && baselineRows.every(event => event.sampleRate === (testcase.app === 'admin' ? 1 : 0.1)))
        check(`${testcase.app} actual POST production context and selected stable session`, received.slice(receivedStart).every(batch => batch.project === config.project && batch.environment === 'production' && batch.app === testcase.app && batch.sessionId === expectedSessionId))
        const firstBatchCount = received.length
        await evaluate('__productionFixture.work("production_later")')
        await waitFor(() => events().some(event => event.action === 'production_later'), 'later automatic background flush')
        check(`${testcase.app} sustained background collection across flush cycles`, received.length > firstBatchCount)
        check(`${testcase.app} route ready includes real guard wait`, events().some(event => event.metric === 'route_ready' && event.value >= 200))
        check(`${testcase.app} dynamic route readiness has the installed business route`, events().some(event => event.metric === 'route_ready' && event.route === '/initial'))
        const documentMetrics = events().filter(event => ['FCP', 'TTFB', 'LCP', 'INP', 'CLS'].includes(event.metric))
        check(`${testcase.app} document vitals preserve the hard-refresh path, not catchall`, documentMetrics.length > 0 && documentMetrics.every(event => event.route === '/initial' && !event.route.includes(':pathMatch')))
        check(`${testcase.app} successful HTTP request keeps original path and strips query`, events().some(event => event.metric === 'http' && event.status === 200 && event.attribution?.path === config.apiBase + '/fixture/business' && !JSON.stringify(event).includes('do-not-collect')))
        if (testcase.app === 'admin') {
          collectorFailure = true
          await evaluate('__productionFixture.work("collector_failure")')
          await waitFor(() => attempts.slice(attemptsStart).some(attempt => attempt.failed), 'collector failure request')
          const business = await evaluate('__productionFixture.work("business_while_collector_down")')
          check('collector failure does not break business request or action', business.code === 200 && business.counter === 4)
          await pause(300)
          check('collector failure creates no alert, toast or window error', await evaluate('__productionFixture.alerts.length===0 && __productionFixture.notifications.length===0 && __productionFixture.errors.length===0'))
          check('collector failure creates no development UI', await panelAbsent())
          collectorFailure = false
          await waitFor(() => events().some(event => event.action === 'business_while_collector_down'), 'bounded retry after collector recovery')
          check('collection resumes after receiver recovery', true)
        }
      } else {
        await pause(5600)
        if (!testcase.enabled) check('disabled production configuration makes zero collector requests', attempts.length === attemptsStart)
        else check('unsampled production client does not emit population samples', events().every(event => event.sampleClass === 'diagnostic'))
      }
      if (testcase.enabled && testcase.sampled) {
        check(`${testcase.app} HTTP 200 business rejection preserves caller result`, (await evaluate('__productionFixture.businessFailure()')).code === 500)
        await waitFor(() => events().some(event => event.metric === 'http' && event.attribution?.path === config.apiBase + '/fixture/business-error'), 'business failure automatic upload')
        check(`${testcase.app} HTTP 200 business rejection is a failed request metric`, events().some(event => event.metric === 'http' && event.status === 200 && event.attribution?.path === config.apiBase + '/fixture/business-error' && event.attribution?.phase === 'error'))
      }
      check(`${JSON.stringify(testcase)} no alert/toast/window errors`, await evaluate('__productionFixture.alerts.length===0 && __productionFixture.notifications.length===0 && __productionFixture.errors.length===0'))
      check(`${JSON.stringify(testcase)} no diagnostic UI after automatic flushes`, await panelAbsent())
      report.cases.push({ ...testcase, receivedBatches: received.length - receivedStart, attempts: attempts.length - attemptsStart, baselineRates: [...new Set(events().filter(event => event.sampleClass === 'baseline').map(event => event.sampleRate))] })
      await evaluate('__productionFixture.dispose()'); await send('Page.navigate', { url: 'about:blank' })
    }
    assert.deepEqual(serverErrors, []); assert.deepEqual(report.errors, []); assert.deepEqual(report.console, [], 'Production should not emit warning/error diagnostics on collector failure')
    report.sourceFilesChanged = []
    for (const [relative, expected] of Object.entries(report.inputs)) {
      const actual = createHash('sha256').update(await readFile(path.join(root, relative))).digest('hex')
      if (actual !== expected) report.sourceFilesChanged.push(relative)
    }
    assert.deepEqual(report.sourceFilesChanged, [], 'Source changed while browser verification ran')
    report.passed = true
    console.log(`[production-observability] PASS ${report.checks.length} checks; ${output}`)
  } catch (error) { report.failure = error.stack ?? String(error); console.error(error); process.exitCode = 1 }
  finally {
    await writeFile(path.join(output, 'report.json'), JSON.stringify(report, null, 2)); await writeFile(path.join(output, 'browser.log'), browserLog); await writeFile(path.join(output, 'README.md'), describe(report.passed ? `PASS ${report.checks.length} checks` : 'FAIL; inspect report.json'))
    if (send && socket?.readyState === WebSocket.OPEN) await Promise.race([send('Browser.close').catch(() => {}), pause(1500)])
    socket?.close()
    if (server) { for (const connection of sockets) connection.destroy(); await new Promise(resolve => server.close(resolve)) }
  }
}
