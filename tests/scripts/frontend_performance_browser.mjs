// Real production-compiled SFCs, local API fixtures. Run through dev_tools/browser/run.mjs.
import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { createHash } from 'node:crypto'
import { createServer } from 'node:http'
import { mkdir, mkdtemp, readFile, writeFile } from 'node:fs/promises'
import { createRequire } from 'node:module'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..')
const ui = path.join(root, 'server_admin_ui')
const output = path.resolve(process.argv[2] || path.join(root, '.agent_tmp/20261102_frontend_performance_browser'))
assert.equal(process.platform, 'win32', 'Use the Windows browser supervisor')
assert.ok(output.startsWith(path.join(root, '.agent_tmp') + path.sep), 'Evidence belongs in .agent_tmp')
const load = createRequire(path.join(ui, 'package.json'))
const { build } = await import(pathToFileURL(load.resolve('vite')).href)
const { default: vue } = await import(pathToFileURL(load.resolve('@vitejs/plugin-vue')).href)
const { default: autoImport } = await import(pathToFileURL(load.resolve('unplugin-auto-import/vite')).href)
const dir = 'src/admin/views/monitor/frontend_performance/'
const filenames = ['index.vue', 'config_dialog.vue', 'trend_panel.vue', 'layout.js', 'model.js', 'http_api.js']
const sources = await Promise.all(filenames.map(file => readFile(path.join(ui, dir, file), 'utf8')))
const sharedFiles = ['src/admin/components/CopyText/index.vue', 'src/admin/components/Pagination/index.vue', 'src/admin/components/table_metric/index.vue', 'src/admin/libs/composables.js', 'src/admin/assets/styles/tokens/index.scss', 'src/admin/assets/styles/element_ui.scss', 'src/admin/assets/styles/utils.scss']
const sharedSources = await Promise.all(sharedFiles.map(file => readFile(path.join(ui, file), 'utf8')))
const sourceHash = createHash('sha256').update([...sources, ...sharedSources].join('\n')).digest('hex')
const config = { enabled: true, projects: [{ id: 'qadmin', name: '测试站点', enabled: true, origins: [] }], alerts: { enabled: true, minSamples: 20, windowMinutes: 15, consecutiveWindows: 2, thresholds: { INP: 200, LCP: 2500, CLS: 0.1, route_ready: 2000, action: 1000, http: 2000 } } }
const fixtureApi = `
const requests=window.requests=[];window.saved=[];window.failSave=false;window.deferred=[];window.deferSummary=false;window.fixtureWarnings=false;window.failAlerts=false;window.deferAlerts=false;window.deferredAlerts=[];
let config=${JSON.stringify(config)};
const row={project:'qadmin',app:'admin',environment:'production',route:'/accounts',action:'refresh',metric:'INP',release:'build-new',device:'desktop',browser:'Chrome',pageSize:500,count:40,p50:80,p75:125.1234,p95:302.4321,max:980,poorCount:5};
export const getFrontendConfig=async()=>({code:200,data:structuredClone(config)});
export const saveFrontendConfig=async data=>{window.saved.push(structuredClone(data));if(window.failSave)return{code:500,msg:'模拟保存失败'};config=structuredClone(data);return{code:200,data:structuredClone(config)}};
export const getFrontendSummary=async params=>{
  requests.push({kind:'summary',...params});const http=params.metric==='http';const rates={errorCount:http?5:null,errorRate:http?.125:null};
  const data={rows:[{...row,...rates,metric:params.metric,route:params.route||'/accounts',action:params.action||'refresh'}],total:65,
  trend:[{app:'admin',pageSize:500,hour:'2026-11-02T10:00:00Z',metric:params.metric,count:20,p75:100,p95:200,...rates},{app:'admin',pageSize:500,hour:'2026-11-02T12:00:00Z',metric:params.metric,count:20,p75:200,p95:300,...rates},{app:'client',pageSize:500,hour:'2026-11-02T12:00:00Z',metric:params.metric,count:10,p75:600,p95:900,...rates},{app:'admin',pageSize:100,hour:'2026-11-02T12:00:00Z',metric:params.metric,count:10,p75:50,p95:90,...rates}],
  releases:[{app:'admin',pageSize:500,release:'build-old',metric:params.metric,count:20,p75:100,p95:200,...rates},{app:'admin',pageSize:500,release:'build-new',metric:params.metric,count:20,p75:200,p95:300,...rates},{app:'client',pageSize:500,release:'build-new',metric:params.metric,count:10,p75:600,p95:900,...rates},{app:'admin',pageSize:100,release:'build-old',metric:params.metric,count:20,p75:100,p95:200,...rates},{app:'admin',pageSize:100,release:'build-new',metric:params.metric,count:20,p75:50,p95:90,...rates}],
  alerts:[{...row,state:'healthy',threshold:400,windows:2,windowEnd:'2026-11-02T12:00:00Z'}],capabilities:{source:'hourly_baseline',aggregationIntervalSeconds:10,aggregationLagSeconds:null,pendingHours:0,trendTruncated:window.fixtureWarnings,releaseTruncated:window.fixtureWarnings,rollupErrors:window.fixtureWarnings?[{hour:'2026-11-02T10:00:00Z',error:'模拟小时聚合失败'}]:[]}};
  if(window.deferSummary)return new Promise(resolve=>window.deferred.push(()=>resolve({code:200,data})));return{code:200,data}
};
export const getFrontendEvents=async params=>{requests.push({kind:'events',...params});return{code:200,data:{rows:[{...row,id:'event-fixture',occurredAt:1793613600000,updatedAt:1793613600100,sessionId:'session-fixture',sampleClass:params.sampleClass||'baseline',sampleRate:1,value:302.4321,pageSize:500,status:200,requestId:'request-fixture',traceId:'trace-fixture',durationParts:{download:25,parse:30},attribution:{phase:'body',script:'assets/slow.js'},capabilities:['event','longtask']}],total:60}}};
export const getFrontendAlerts=async params=>{
 requests.push({kind:'alerts',...params});
 const rows=[{...row,id:'alert-1',updatedAt:'2026-11-02T12:00:00Z',windowEnd:'2026-11-02T12:00:00Z',p75:250.123456,threshold:200,state:'breach'},{...row,id:'alert-2',updatedAt:'2026-11-02T12:15:00Z',windowEnd:'2026-11-02T12:15:00Z',p75:120,threshold:200,state:'healthy'}].filter(row=>!params.state||row.state===params.state);
 const response=window.failAlerts?{code:500,msg:'模拟告警读取失败'}:{code:200,data:{rows,total:65}};
 if(window.deferAlerts)return new Promise(resolve=>window.deferredAlerts.push(()=>resolve(response)));return response;
};`
const virtuals = {
  '@/admin/store/modules/app.js': `import{reactive}from'vue';const app=reactive({size:'small',device:innerWidth<768?'mobile':'desktop'});window.addEventListener('resize',()=>app.device=innerWidth<768?'mobile':'desktop');export default()=>app;`,
  '@/admin/libs/permission.js': 'export const checkPermi=()=>true;',
  '@/shared/libs/lib.js': `export const formatDateTime=value=>new Date(value).toISOString().replace('T',' ').slice(0,19);`,
  '@/admin/libs/modal.js': 'export const copyToClipboard=async value=>{window.copied=String(value)};',
  '@/admin/libs/display.js': `export const useAdminDisplay=()=>({preferences:{interaction:'copy'}});`,
  '@/admin/libs/page_pref.js': `export const pageSizes=[10,20,30,50,100,200,300,500,1000];export const initPageSize=(_key,fallback)=>fallback;export const savePageSize=()=>{};`,
  '@/admin/libs/table_popper.js': `export const useTablePopper=()=>({btn:()=>['el-button','el-button--small']});`,
  '@/shared/libs/frontend_observability.js': "window.readyContexts=[];window.navigationRevision=1;export const captureFrontendContext=()=>({route:'/frontend_performance',navigationRevision:window.navigationRevision});export const beginFrontendAction=()=>({end:async()=>{},cancel:()=>{}});export const markFrontendRouteReady=context=>{window.readyContexts.push(context)};",
}
const entry = `import {createApp,computed,h,KeepAlive,ref} from 'vue';import ElementPlus from 'element-plus';import * as icons from '@element-plus/icons-vue';import 'element-plus/dist/index.css';import '@/admin/assets/styles/tokens/index.scss';import '@/admin/assets/styles/element_ui.scss';import '@/admin/assets/styles/utils.scss';import App from '@/admin/views/monitor/frontend_performance/index.vue';window.showApp=ref(true);window.app=createApp({render:()=>h(KeepAlive,{},()=>window.showApp.value?h(App):null)});for(const [name,icon]of Object.entries(icons))window.app.component(name,icon);window.app.use(ElementPlus,computed(()=>({size:'small'}))).mount('#app');window.ready=true;`
const result = await build({ configFile: false, root: ui, logLevel: 'error', define: { 'process.env.NODE_ENV': '"production"' },
  plugins: [{ name: 'frontend-performance-fixture', enforce: 'pre',
    resolveId: id => {
      if (id.endsWith('virtual:frontend-performance')) return '\0frontend-entry'
      const key = Object.keys(virtuals).find(key => id === key || id.replace(/\\/g, '/').endsWith('/src/' + key.slice(2)))
      if (key) return '\0stub:' + key
    },
    load: id => id === '\0frontend-entry' ? entry : id.startsWith('\0stub:') ? virtuals[id.slice(6)] : undefined,
    transform(code, id) {
      const normalized = id.replace(/\\/g, '/')
      if (normalized.endsWith('/frontend_performance/http_api.js')) return fixtureApi
      if (normalized.endsWith('/frontend_performance/index.vue')) return code.replace('</script>', '\nwindow.fixture={filters,search,view,switchView,summary,summaryPage,summaryLimit,paginateSummary,pageSizes,summaryTable,eventTable,eventPage,loadSummary,loadEvents,applied,events,loading,error,selected,detailVisible,configVisible,alertsVisible,alertRows,alertPage,alertLimit,alertTotal,alertState,alertError,alertsLoading,loadAlerts,filterAlerts,paginateAlerts};\n</script>')
      if (normalized.endsWith('/frontend_performance/config_dialog.vue')) return code.replace('</script>', '\nwindow.configFixture={form,save,loading,saving,error,visible};\n</script>')
      if (normalized.endsWith('/frontend_performance/trend_panel.vue')) return code.replace('</script>', '\nwindow.trendFixture={comparisonApp,comparisonPageSize,chartMeasure,baseline,current,comparison};\n</script>')
    },
  }, vue(), autoImport({ imports: ['vue'], dts: false })], resolve: { alias: { '@': path.join(ui, 'src') } },
  build: { write: false, minify: false, lib: { entry: 'virtual:frontend-performance', formats: ['iife'], name: 'FrontendPerformance' } },
})
const assets = (Array.isArray(result) ? result : [result]).flatMap(item => item.output)
const script = assets.filter(item => item.type === 'chunk').map(item => item.code).join('\n')
let css = assets.filter(item => item.type === 'asset' && item.fileName.endsWith('.css')).map(item => item.source).join('\n')
const { createGenerator } = await import(pathToFileURL(load.resolve('unocss')).href)
const { default: unoConfig } = await import(pathToFileURL(path.join(ui, 'uno.config.ts')).href)
css += (await (await createGenerator({ ...unoConfig, safelist: [], presets: unoConfig.presets.filter(preset => !String(preset.name).includes('icons')) })).generate(sources.join('\n'))).css
await mkdir(output, { recursive: true })
await writeFile(path.join(output, 'README.md'), '# Qadmin frontend performance UI verification\n\nDate: 2026-11-02. Production-compiled current qadmin SFCs and real CopyText/Pagination components. Local API, auth/store, and clipboard fixtures; no production/development database writes.\n\nRun: node D:/code/ssx/llysc/server_data/dev_tools/browser/run.mjs --cwd D:/code/ssx/qadmin -- tests/scripts/frontend_performance_browser.mjs .agent_tmp/20261102_frontend_performance_browser\n\nResults: browser_results.json; desktop/mobile screenshots. HTTP fixtures verify UI parameter contracts and response handling, not backend authorization, global SQL sorting, ClickHouse integration, or OS clipboard. Supervisor records Job Object process cleanup separately.\n')
const server = createServer((req, res) => {
  res.setHeader('Content-Type', req.url === '/fixture.js' ? 'text/javascript;charset=utf-8' : 'text/html;charset=utf-8')
  res.end(req.url === '/fixture.js' ? script : `<html data-admin-theme="default" data-admin-size="small"><head><meta name="viewport" content="width=device-width, initial-scale=1"><style>${css}\nbody{margin:0;font:14px Arial}.app-container{padding:16px}</style></head><body><div id="app"></div><script src="/fixture.js"></script></body></html>`)
})
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
const profile = await mkdtemp(path.join(output, 'profile_'))
const browser = spawn('C:/Program Files/Google/Chrome/Application/chrome.exe', ['--headless=new', '--disable-background-networking', '--disable-extensions', '--no-first-run', '--do-not-de-elevate', '--remote-debugging-port=0', '--user-data-dir=' + profile], { stdio: 'ignore' })
const evidence = { browserPid: browser.pid, profile, sourceHash, sources: [...filenames.map(file => dir + file), ...sharedFiles], api: 'local fixtures; no live backend or database', checks: [], errors: [] }
let socket, send
try {
  let port
  for (let attempt = 0; attempt < 150 && !port; attempt++) { try { port = (await readFile(path.join(profile, 'DevToolsActivePort'), 'utf8')).split(/\r?\n/)[0] } catch {} if (!port) await new Promise(resolve => setTimeout(resolve, 100)) }
  assert.ok(port, 'Chrome CDP port')
  const target = await (await fetch(`http://127.0.0.1:${port}/json/new?about:blank`, { method: 'PUT' })).json()
  socket = new WebSocket(target.webSocketDebuggerUrl)
  await new Promise((resolve, reject) => { socket.onopen = resolve; socket.onerror = reject })
  let sequence = 0
  const pending = new Map()
  send = (method, params = {}) => new Promise((resolve, reject) => { const id = ++sequence; const timer = setTimeout(() => { pending.delete(id); reject(Error('CDP timeout ' + method)) }, 10000); pending.set(id, { resolve: value => { clearTimeout(timer); resolve(value) }, reject: error => { clearTimeout(timer); reject(error) } }); socket.send(JSON.stringify({ id, method, params })) })
  socket.onmessage = ({ data }) => { const event = JSON.parse(data); if (event.id) { const call = pending.get(event.id); if (call) { pending.delete(event.id); event.error ? call.reject(event.error) : call.resolve(event.result) } } else if (event.method === 'Runtime.exceptionThrown') evidence.errors.push(event.params.exceptionDetails); else if (event.method === 'Runtime.consoleAPICalled' && event.params.type === 'error') evidence.errors.push(event.params) }
  const evaluate = async expression => { const value = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); if (value.exceptionDetails) throw Error(JSON.stringify(value.exceptionDetails)); return value.result.value }
  const waitFor = async expression => { for (let i = 0; i < 150; i++) { if (await evaluate(expression)) return; await new Promise(resolve => setTimeout(resolve, 50)) } throw Error('Wait failed: ' + expression + '\n' + JSON.stringify(evidence.errors)) }
  const click = text => evaluate(`[...document.querySelectorAll('button')].find(node=>node.textContent.trim()===${JSON.stringify(text)}).click()`)
  await send('Runtime.enable'); await send('Page.enable')
  for (const width of [1440, 390]) {
    await send('Emulation.setDeviceMetricsOverride', { width, height: 900, deviceScaleFactor: 1, mobile: width < 600 })
    await send('Page.navigate', { url: `http://127.0.0.1:${server.address().port}/?width=${width}` })
    await waitFor('window.ready && window.fixture?.summary.value.rows.length===1 && !window.fixture.loading.value')
    await evaluate("fixture.filters.value.route='/slow';fixture.filters.value.action='refresh';fixture.filters.value.pageSize='500';fixture.search()")
    await waitFor("!fixture.loading.value && fixture.summary.value.rows[0]?.route==='/slow'")
    await evaluate("[...fixture.summaryTable.value.$el.querySelectorAll('.copy-text')].find(node=>node.textContent.trim()==='125.12 ms').click()")
    assert.equal(await evaluate('window.copied'), '125.1234', 'Click copies raw percentile precision')
    if (width === 390) assert.ok(await evaluate("(()=>{const el=fixture.summaryTable.value.$el.querySelector('.el-scrollbar__wrap');el.scrollLeft=500;return el.scrollWidth>el.clientWidth&&el.scrollLeft>0})()"), 'Wide table scrolls internally on mobile')
    assert.equal((await evaluate('requests.at(-1)')).action, 'refresh')
    assert.equal((await evaluate('requests.at(-1)')).pageSize, 500)
    assert.ok(await evaluate('fixture.pageSizes.includes(1000)'), 'Full global page-size options available')
    await evaluate('fixture.summaryLimit.value=1000;fixture.paginateSummary()')
    await waitFor('requests.at(-1).limit===1000 && !fixture.loading.value')
    await evaluate("fixture.summaryTable.value.sort('p75','ascending')")
    await waitFor("requests.at(-1).sort==='p75' && requests.at(-1).order==='asc' && !fixture.loading.value")
    await evaluate('fixture.summaryPage.value=2;fixture.loadSummary()')
    await waitFor('requests.at(-1).page===2 && !fixture.loading.value')
    await evaluate('fixture.summaryLimit.value=20;fixture.paginateSummary()')
    await waitFor('requests.at(-1).page===1 && requests.at(-1).limit===20 && !fixture.loading.value')
    await evaluate("fixture.summaryTable.value.sort('count','descending')")
    await waitFor("requests.at(-1).sort==='count' && requests.at(-1).page===1 && !fixture.loading.value")
    await evaluate("window.deferSummary=true;fixture.filters.value.route='/old';fixture.search();fixture.filters.value.route='/new';fixture.search();void 0")
    await waitFor('deferred.length===2')
    await evaluate('deferred[1]()')
    await waitFor("fixture.summary.value.rows[0]?.route==='/new'")
    await evaluate('deferred[0]();window.deferSummary=false')
    assert.equal(await evaluate('fixture.summary.value.rows[0].route'), '/new')
    await evaluate("deferred.length=0;readyContexts.length=0;window.deferSummary=true;fixture.loadSummary();window.navigationRevision++;void 0")
    await waitFor('deferred.length===1')
    await evaluate('deferred[0]();window.deferSummary=false')
    await waitFor('!fixture.loading.value && readyContexts.length===1')
    assert.equal(await evaluate('readyContexts[0].navigationRevision'), 1, 'Ready uses the navigation captured at request start')
    await evaluate("deferred.length=0;readyContexts.length=0;window.deferSummary=true;fixture.loadSummary();window.showApp.value=false;void 0")
    await waitFor('deferred.length===1 && !fixture.loading.value')
    await evaluate('deferred[0]();window.deferSummary=false')
    assert.equal(await evaluate('readyContexts.length'), 0, 'Deactivated page cannot mark another route ready')
    await evaluate('window.showApp.value=true')
    await waitFor('document.querySelector("[data-act=events]")')
    await click('查看样本')
    await waitFor("fixture.view.value==='events' && !fixture.loading.value && fixture.events.value.rows.length===1")
    assert.equal((await evaluate('requests.at(-1)')).sampleClass, 'baseline')
    assert.equal((await evaluate('requests.at(-1)')).action, 'refresh')
    assert.equal((await evaluate('requests.at(-1)')).pageSize, 500)
    await click('详情')
    await waitFor('fixture.detailVisible.value')
    await evaluate("[...document.querySelectorAll('.el-dialog .copy-text')].find(node=>node.textContent.trim()==='302.43 ms').click()")
    assert.equal(await evaluate('window.copied'), '302.4321', 'Detail text click copies raw precision')
    await click('复制完整详情')
    assert.equal(JSON.parse(await evaluate('window.copied')).value, 302.4321)
    assert.ok(await evaluate("document.body.innerText.includes('request-fixture') && document.body.innerText.includes('longtask')"))
    await evaluate('fixture.detailVisible.value=false')
    await new Promise(resolve => setTimeout(resolve, 250))
    await click('监控设置')
    await waitFor('configFixture.form.value && !configFixture.loading.value')
    await evaluate("configFixture.form.value.projects[0].name='修改后项目';window.failSave=true")
    await new Promise(resolve => setTimeout(resolve, 400))
    const dialogBefore = await evaluate("(()=>{const r=[...document.querySelectorAll('.el-dialog')].find(node=>node.offsetParent).getBoundingClientRect();return {x:r.x,y:r.y,width:r.width,height:r.height}})()")
    await click('保存并关闭')
    await waitFor("configFixture.error.value==='模拟保存失败' && !configFixture.saving.value")
    assert.equal(await evaluate('configFixture.visible.value'), true)
    assert.equal(await evaluate('configFixture.form.value.projects[0].name'), '修改后项目')
    const dialogFailed = await evaluate("(()=>{const r=[...document.querySelectorAll('.el-dialog')].find(node=>node.offsetParent).getBoundingClientRect();return {x:r.x,y:r.y,width:r.width,height:r.height}})()")
    for (const key of ['x', 'y', 'width', 'height']) assert.ok(Math.abs(dialogBefore[key] - dialogFailed[key]) < 2, 'Dialog changed after error: ' + key)
    assert.ok(await evaluate("(()=>{const r=[...document.querySelectorAll('.el-dialog__footer')].find(node=>node.offsetParent).getBoundingClientRect();return r.top>=0&&r.bottom<=innerHeight})()"), 'Dialog actions visible')
    await writeFile(path.join(output, `frontend_config_${width}.png`), Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64'))
    await evaluate('window.failSave=false')
    await click('保存')
    await waitFor('window.saved.length===2 && !configFixture.saving.value')
    assert.equal(await evaluate('configFixture.visible.value'), true)
    assert.equal(await evaluate('configFixture.form.value.projects[0].name'), '修改后项目')
    await click('保存并关闭')
    await waitFor('!configFixture.visible.value && window.saved.length===3')
    await evaluate("fixture.filters.value.hours=4320;fixture.switchView('events')")
    await waitFor('requests.at(-1).hours===720 && !fixture.loading.value')
    await evaluate("fixture.switchView('trends')")
    await waitFor("document.body.innerText.includes('版本对比') && document.querySelector('canvas') && !fixture.loading.value")
    await evaluate("trendFixture.comparisonApp.value='admin';trendFixture.comparisonPageSize.value=500;trendFixture.baseline.value='build-old';trendFixture.current.value='build-new'")
    await waitFor('trendFixture.comparison.value?.delta===100')
    await evaluate('trendFixture.comparisonPageSize.value=100')
    await waitFor('trendFixture.comparison.value?.delta===-50')
    await evaluate("trendFixture.comparisonApp.value='client'")
    await waitFor('trendFixture.comparison.value===null')
    await evaluate("window.fixtureWarnings=true;fixture.filters.value.metric='http';fixture.switchView('summary')")
    await waitFor('!fixture.loading.value && fixture.summary.value.capabilities.trendTruncated')
    assert.ok(await evaluate("document.body.innerText.includes('12.5%') && document.body.innerText.includes('模拟小时聚合失败') && document.body.innerText.includes('趋势数据达到返回上限') && document.body.innerText.includes('版本数据达到返回上限')"))
    await evaluate("fixture.summaryTable.value.sort('errorRate','descending')")
    await waitFor("requests.at(-1).sort==='errorRate' && !fixture.loading.value")
    await evaluate("window.fixtureWarnings=false;fixture.switchView('trends')")
    await waitFor('!fixture.loading.value && !!window.trendFixture')
    await evaluate("trendFixture.chartMeasure.value='errorRate'")
    await waitFor("document.body.innerText.includes('失败率')")
    await evaluate("fixture.filters.value.metric='INP';fixture.filters.value.app='admin';fixture.switchView('summary')")
    await waitFor('!fixture.loading.value')
    await click('告警记录')
    await waitFor('fixture.alertRows.value.length===2 && !fixture.alertsLoading.value')
    await new Promise(resolve => setTimeout(resolve, 350))
    assert.ok(await evaluate("document.body.innerText.includes('持续超标') && document.body.innerText.includes('已恢复')"))
    const alertQuery = await evaluate("requests.filter(row=>row.kind==='alerts').at(-1)")
    assert.deepEqual({ project: alertQuery.project, app: alertQuery.app, environment: alertQuery.environment }, { project: 'qadmin', app: 'admin', environment: 'production' })
    await evaluate("[...document.querySelectorAll('.el-dialog .copy-text')].find(node=>node.textContent.trim()==='250.12 ms').click()")
    assert.equal(await evaluate('window.copied'), '250.123456', 'Alert copies full precision')
    if (width === 390) assert.ok(await evaluate("(()=>{const el=document.querySelector('.el-dialog .el-table .el-scrollbar__wrap');el.scrollLeft=500;const ok=el.scrollWidth>el.clientWidth&&el.scrollLeft>0;el.scrollLeft=0;return ok})()"), 'Alert table scrolls internally on mobile')
    await evaluate("document.querySelector('.el-dialog .el-select__wrapper').click()")
    await waitFor("[...document.querySelectorAll('.el-select-dropdown__item')].some(node=>node.textContent.trim()==='已恢复' && node.offsetParent)")
    await evaluate("[...document.querySelectorAll('.el-select-dropdown__item')].find(node=>node.textContent.trim()==='已恢复' && node.offsetParent).click()")
    await waitFor("requests.at(-1).state==='healthy' && !fixture.alertsLoading.value && fixture.alertRows.value.length===1")
    assert.equal(await evaluate('fixture.alertRows.value[0].state'), 'healthy')
    await evaluate("document.querySelector('.el-dialog__footer .btn-next').click()")
    await waitFor("requests.at(-1).kind==='alerts' && requests.at(-1).page===2 && !fixture.alertsLoading.value")
    await evaluate('fixture.alertLimit.value=1000;fixture.paginateAlerts()')
    await waitFor("requests.at(-1).kind==='alerts' && requests.at(-1).limit===1000 && requests.at(-1).page===1 && !fixture.alertsLoading.value")
    await evaluate("window.failAlerts=true;fixture.loadAlerts()")
    await waitFor("fixture.alertError.value==='模拟告警读取失败' && !fixture.alertsLoading.value")
    assert.equal(await evaluate('fixture.alertRows.value.length'), 0, 'Failed query cannot present stale rows as current')
    assert.ok(await evaluate("document.body.innerText.includes('模拟告警读取失败')"))
    await evaluate('window.failAlerts=false')
    await click('刷新记录')
    await waitFor('fixture.alertError.value==="" && fixture.alertRows.value.length===1 && !fixture.alertsLoading.value')
    await evaluate("window.deferAlerts=true;fixture.alertState.value='breach';fixture.filterAlerts();fixture.alertState.value='healthy';fixture.filterAlerts();void 0")
    await waitFor('deferredAlerts.length===2')
    await evaluate('deferredAlerts[1]()')
    await waitFor('!fixture.alertsLoading.value')
    await evaluate('deferredAlerts[0]();window.deferAlerts=false')
    assert.equal(await evaluate('fixture.alertRows.value[0].state'), 'healthy', 'Late alert response cannot overwrite selected state')
    await evaluate('fixture.alertPage.value=2;fixture.loadAlerts()')
    await waitFor("requests.at(-1).page===2 && !fixture.alertsLoading.value")
    await evaluate("fixture.alertState.value='';fixture.filterAlerts()")
    await waitFor("requests.at(-1).page===1 && requests.at(-1).state==='' && !fixture.alertsLoading.value && fixture.alertRows.value.length===2")
    assert.ok(await evaluate("(()=>{const r=document.querySelector('.el-dialog__footer').getBoundingClientRect();return r.top>=0&&r.bottom<=innerHeight})()"), 'Alert pagination remains in viewport')
    await writeFile(path.join(output, `frontend_alerts_${width}.png`), Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64'))
    await evaluate("deferredAlerts.length=0;window.deferAlerts=true;fixture.alertState.value='breach';fixture.filterAlerts();void 0")
    await waitFor('deferredAlerts.length===1')
    await evaluate("document.querySelector('.el-dialog__headerbtn').click()")
    await waitFor('!fixture.detailVisible.value && !fixture.alertsLoading.value')
    await evaluate('deferredAlerts[0]();window.deferAlerts=false')
    assert.equal(await evaluate('fixture.alertRows.value.length'), 2, 'Closed dialog ignores inflight response')
    if (width === 390) assert.ok(await evaluate('document.documentElement.scrollWidth<=innerWidth+1'), 'No page-wide horizontal overflow')
    await new Promise(resolve => setTimeout(resolve, 500))
    assert.equal(await evaluate("[...document.querySelectorAll('.el-overlay')].filter(node=>getComputedStyle(node).display!=='none').length"), 0)
    await writeFile(path.join(output, `frontend_performance_${width}.png`), Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64'))
    evidence.checks.push({ width, passed: ['filters reach API', 'recorded page-size numeric filter and drilldown', 'percentile click copies full precision', 'global pagination permits 1000', 'global sort and reset page', 'pagination reaches API', 'page size resets first page', 'stale response ignored', 'readiness owns captured navigation revision', 'deactivated page ignores late response', 'drilldown action and baseline', 'detail text click copies full precision', 'detail exact JSON copy and capability', 'failed save keeps input and dialog', 'stable dialog and visible actions', 'save stays open', 'save and close closes', 'raw retention capped', 'trend renders', 'versions compare same sampling entry and page size', 'HTTP failure rate and server sort', 'truncation and rollup failure visible', 'HTTP failure-rate trend', 'persistent alert/recovery records', 'alerts scope project app environment', 'alert text copy full precision', 'alert state select reaches API', 'alert next-page button reaches API', 'alert page-size 1000 resets page', 'alert failure visible and stale rows cleared', 'alert retry recovers', 'alert stale response ignored', 'alert state resets page', 'alert pagination in viewport', 'closed alert dialog ignores inflight response', ...(width === 390 ? ['mobile summary internal horizontal scroll', 'mobile alert internal horizontal scroll'] : [])] })
  }
  assert.deepEqual(evidence.errors, [])
  const after = await Promise.all([...filenames.map(file => path.join(ui, dir, file)), ...sharedFiles.map(file => path.join(ui, file))].map(file => readFile(file, 'utf8')))
  evidence.sourceHashAfter = createHash('sha256').update(after.join('\n')).digest('hex')
  assert.equal(evidence.sourceHashAfter, evidence.sourceHash, 'Verified source did not change during the run')
  evidence.passed = true
  console.log(JSON.stringify({ passed: true, viewports: evidence.checks.length, checks: evidence.checks.reduce((n, row) => n + row.passed.length, 0) }))
} catch (error) { evidence.failure = error.stack; if (send) await writeFile(path.join(output, 'failure.png'), Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64')).catch(() => {}); throw error }
finally {
  await writeFile(path.join(output, 'browser_results.json'), JSON.stringify(evidence, null, 2))
  if (send) await Promise.race([send('Browser.close').catch(() => {}), new Promise(resolve => setTimeout(resolve, 1000))])
  socket?.close()
  await new Promise(resolve => server.close(resolve))
}
