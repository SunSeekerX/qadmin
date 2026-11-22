import { createApp, nextTick } from 'vue'
import { createFrontendObservability } from '@llysc/frontend-observability'
import { installVueObservability } from '@llysc/frontend-observability/vue'

import { env, isDevelopment, loadPerformanceDebugPanel } from './env.js'

let telemetry = null
let vueTelemetry = null
let debugApp = null
let debugRoot = null
let warningAt = 0
let generation = 0
let navigationRevision = 0
let removeNavigationHook = null
const pendingFrames = new Set()

// Observability is a side channel: failures must never change request or component behavior.
const reportFailure = (error) => {
  // Production transport failures stay in bounded SDK diagnostics, never UI/error reporting.
  if (!isDevelopment) return
  if (Date.now() - warningAt < 60000) return
  warningAt = Date.now()
  console.warn('[FrontendObservability]', error)
}
const safely = (operation) => {
  try { return operation() } catch (error) { reportFailure(error); return undefined }
}

export const captureFrontendContext = () => {
  const state = safely(() => telemetry?.getContext())
  return state ? { route: state.route, pageSize: state.pageSize, navigationRevision } : {}
}

export const normalizePerformanceRequestPath = (value) => {
  let pathname
  try { pathname = new URL(String(value ?? '/'), location.href).pathname } catch { pathname = String(value ?? '/').split(/[?#]/)[0] }
  // Online-session management paths contain administrator tokens.
  // Keep request/error behavior unchanged; only the new metric dimensions use templates.
  return pathname
    .replace(/(\/monitor\/online\/)[^/]+/, '$1:token')
}

export const recordFrontendHttp = (input) => safely(() => telemetry?.recordHttp({
  ...input, path: input.performancePath ?? input.path,
}))

// Explicit data owners call this after committing their critical page state, including empty data.
export const markFrontendRouteReady = (extra = {}) => {
  if (extra.navigationRevision != null && extra.navigationRevision !== navigationRevision) return Promise.resolve(false)
  if (extra.route && extra.route !== captureFrontendContext().route) return Promise.resolve(false)
  if (extra.pageSize != null) safely(() => telemetry?.setContext({ pageSize: extra.pageSize }))
  return safely(() => vueTelemetry?.markRouteReady(extra.route, extra).catch(reportFailure)) ?? Promise.resolve(false)
}

export const beginFrontendAction = (name, context = {}) => {
  const owner = telemetry
  const ownerNavigation = navigationRevision
  const startedRoute = captureFrontendContext().route
  const measurement = safely(() => owner?.startAction(name, context))
  let settled = false
  let cancelled = false
  const ownedFrames = new Set()
  return {
    cancel() {
      settled = true
      cancelled = true
      measurement?.cancel()
      for (const finish of [...ownedFrames]) finish()
    },
    async end(extra) {
      if (settled || !measurement) return false
      settled = true
      try {
        await nextTick()
        if (document.visibilityState === 'hidden') { measurement.cancel(); return false }
        // Paint opportunities, not a claim of exact rasterization completion.
        for (let index = 0; index < 2; index++) {
          if (cancelled || owner !== telemetry || ownerNavigation !== navigationRevision) { measurement.cancel(); return false }
          const painted = await new Promise(resolve => {
            pendingFrames.add(finish)
            ownedFrames.add(finish)
            const frame = requestAnimationFrame(() => finish(true))
            const timeout = setTimeout(() => finish(false), 1000)
            function finish(painted = false) { cancelAnimationFrame(frame); clearTimeout(timeout); pendingFrames.delete(finish); ownedFrames.delete(finish); resolve(painted) }
          })
          if (!painted) { measurement.cancel(); return false }
        }
        if (cancelled || owner !== telemetry || ownerNavigation !== navigationRevision || captureFrontendContext().route !== startedRoute) { measurement.cancel(); return false }
        return measurement.end(extra)
      } catch (error) { measurement.cancel(); reportFailure(error); return false }
    },
  }
}

// Shared tables measure only a committed table update, never page/network completion.
export const beginTableRender = (pageSize) => beginFrontendAction('table.render', { pageSize })

export const configureFrontendObservability = ({ app, router, appName, getBase }) => {
  disposeFrontendObservability()
  const currentGeneration = ++generation
  const resolvedEnvironment = env.appEnv || (isDevelopment ? 'development' : 'production')
  safely(() => {
    const initialRoute = router.resolve(location.pathname)
    const initialTemplate = initialRoute.matched.at(-1)?.path
    telemetry = createFrontendObservability({
      project: env.performanceProject,
      app: appName,
      environment: resolvedEnvironment,
      release: env.buildHash || env.appVersion || 'unknown',
      route: initialTemplate && !initialTemplate.includes(':pathMatch') ? initialTemplate : normalizePerformanceRequestPath(location.pathname),
      endpoint: () => env.performanceEndpoint || String(getBase()).replace(/\/+$/, '') + '/monitor/frontend/events',
      normalizeRequestPath: normalizePerformanceRequestPath,
      sampleRate: resolvedEnvironment === 'production' ? (appName === 'admin' ? 1 : 0.1) : 1,
      enabled: env.performanceEnabled,
      onError: reportFailure,
    })
    vueTelemetry = installVueObservability({ app, router, sdk: telemetry, nextTick, development: isDevelopment })
    removeNavigationHook = router.beforeEach(() => { navigationRevision++ })
  })
  if (loadPerformanceDebugPanel && telemetry && vueTelemetry) {
    // Separate app avoids recording diagnostics-panel renders in the inspected application's hooks.
    void loadPerformanceDebugPanel().then(({ default: Panel }) => {
      if (currentGeneration !== generation || !telemetry) return
      debugRoot = document.createElement('div')
      debugRoot.dataset.frontendDiagnostics = ''
      document.body.appendChild(debugRoot)
      debugApp = createApp(Panel, { sdk: telemetry, adapter: vueTelemetry })
      debugApp.mount(debugRoot)
    }).catch(reportFailure)
  }
  return { dispose: disposeFrontendObservability }
}

export const disposeFrontendObservability = () => {
  generation++
  removeNavigationHook?.()
  removeNavigationHook = null
  for (const finish of [...pendingFrames]) finish()
  safely(() => debugApp?.unmount())
  debugApp = null
  debugRoot?.remove()
  debugRoot = null
  safely(() => vueTelemetry?.dispose())
  safely(() => telemetry?.dispose())
  vueTelemetry = null
  telemetry = null
}

if (import.meta.hot) import.meta.hot.dispose(disposeFrontendObservability)
