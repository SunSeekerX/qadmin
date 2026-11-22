import { createApp, defineComponent, h, nextTick, onMounted, ref } from 'vue'
import { createRouter, createWebHistory, RouterView } from 'vue-router'
import { stableSample } from '@llysc/frontend-observability'

import * as observability from '@/shared/libs/frontend_observability.js'
import { createHttp } from '@/shared/libs/http.js'
import { env, isDevelopment } from '@/shared/libs/env.js'
import * as backends from '@/shared/libs/backend_config.js'

const query = new URLSearchParams(location.search)
const appName = query.get('app') || 'admin'
const getBase = appName === 'client' && backends.getClientBaseApi ? backends.getClientBaseApi : backends.getBaseApi
const expectedSampled = query.get('sampled') !== 'false'
let sessionId
for (let index = 0; index < 10000; index++) {
  const candidate = 'production-fixture-' + index
  if (stableSample(candidate, appName === 'admin' ? 1 : 0.1) === expectedSampled) { sessionId = candidate; break }
}
if (!sessionId) throw new Error('Could not find deterministic sampled session')
sessionStorage.setItem(`frontend-observability:${env.performanceProject}:${appName}:production:session`, sessionId)
const counter = ref(0)
const fixture = window.__productionFixture = { ready: false, appName, sessionId, expectedSampled, env, isDevelopment, counter, alerts: [], notifications: [], errors: [], completedRoutes: [] }
window.alert = text => fixture.alerts.push(String(text))
window.addEventListener('error', event => { if (event.error) fixture.errors.push(event.error.stack ?? String(event.error)) })
window.addEventListener('unhandledrejection', event => fixture.errors.push(String(event.reason)))
const observer = new MutationObserver(records => {
  for (const record of records) for (const node of record.addedNodes) {
    if (node.nodeType !== 1) continue
    if (node.matches('.el-message,.el-notification,[role=alert]') || node.querySelector('.el-message,.el-notification,[role=alert]')) fixture.notifications.push(node.textContent)
  }
})
observer.observe(document.body, { childList: true, subtree: true })
const Page = defineComponent({ name: 'ProductionFixturePage', setup() {
  onMounted(async () => { const context = observability.captureFrontendContext(); fixture.completedRoutes.push({ context, accepted: await observability.markFrontendRouteReady(context) }) })
  return () => h('main', [h('h1', 'Application page'), h('p', { id: 'business-counter' }, 'Completed actions: ' + counter.value)])
} })
const router = createRouter({ history: createWebHistory(), routes: [{ path: '/:pathMatch(.*)*', component: { render: () => h('p', 'Not found') } }] })
fixture.initialMatchedTemplate = router.resolve(router.options.history.location).matched.at(-1)?.path
const app = createApp({ name: 'ProductionFixtureRoot', render: () => h(RouterView, {}, { default: ({ Component, route }) => Component ? h(Component, { key: route.path }) : null }) })
fixture.vueProfiling = () => ({ performance: app.config.performance, globalMixins: app._context.mixins.length })
observability.configureFrontendObservability({ app, router, appName, getBase })
// Reproduce a hard refresh before server-provided menu routes have been registered.
await new Promise(resolve => setTimeout(resolve, 100))
for (const path of ['/initial', '/other']) router.addRoute({ path, component: Page })
fixture.dynamicRoutesInstalled = true
router.beforeEach(async to => { if (to.path === '/initial') await new Promise(resolve => setTimeout(resolve, 250)) })
app.use(router); app.mount('#app')
const http = createHttp({ baseURL: getBase, timeout: 5000 })
fixture.businessFailure = () => http({ url: '/fixture/business-error' })
fixture.work = async name => {
  const operation = observability.beginFrontendAction(name)
  const response = await http({ url: '/fixture/business', params: { private: 'do-not-collect' } })
  if (response.code !== 200) throw new Error('Business request failed')
  counter.value++
  return { code: response.code, counter: counter.value, recorded: await operation.end() }
}
fixture.dispose = () => { observer.disconnect(); observability.disposeFrontendObservability(); app.unmount() }
await router.isReady(); await nextTick()
fixture.ready = true
