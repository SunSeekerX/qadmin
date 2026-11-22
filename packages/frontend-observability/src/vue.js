import { normalizeRoute } from './index.js'

const componentName = instance => String(instance.$options.name ?? instance.$options.__name ?? 'Anonymous').slice(0, 100)
const routeTemplate = route => route?.matched?.at(-1)?.path ?? route?.path ?? '/'

// Pass Vue's nextTick explicitly so the core/package never forces a second Vue runtime.
export const installVueObservability = ({ app, router, sdk, development = false, nextTick, runtime = globalThis, ignoredComponents = ['PerformanceDebugPanel', 'FrontendPerformanceDebugPanel', 'ObservabilityDebugPanel', 'performance_debug_panel'] }) => {
  if (typeof nextTick !== 'function') throw new Error('Vue nextTick must be provided')
  let disposed = false
  let debug = development && sdk.snapshot().debug
  let currentRoute = normalizeRoute(routeTemplate(router.currentRoute.value))
  let pendingRoute = null
  let pendingRoutePath = ''
  let revision = 0
  let timer = null
  let totalUpdates = 0
  let totalComponents = 0
  let overflow = 0
  const pendingFrames = new Set()
  const components = new Map()
  let mounted = new WeakSet()
  const updateStarted = new WeakMap()
  const renderReasons = new WeakMap()
  const performanceBefore = app.config.performance
  const ignoredNames = new Set(ignoredComponents)
  const ignored = instance => {
    let cursor = instance
    // Ignore the panel's descendants as well: diagnostics must not measure their own rendering feedback.
    for (let depth = 0; cursor && depth < 100; depth++, cursor = cursor.$parent) {
      if (ignoredNames.has(componentName(cursor))) return true
    }
    return false
  }
  const now = () => runtime.performance.now()
  const frame = () => new Promise(resolve => {
    let frameId
    let timeout
    const finish = (painted = false) => {
      runtime.cancelAnimationFrame(frameId)
      runtime.clearTimeout(timeout)
      runtime.document.removeEventListener('visibilitychange', hidden)
      pendingFrames.delete(finish)
      resolve(painted === true)
    }
    const hidden = () => { if (runtime.document.visibilityState === 'hidden') finish() }
    pendingFrames.add(finish)
    runtime.document.addEventListener('visibilitychange', hidden)
    frameId = runtime.requestAnimationFrame(() => finish(true))
    timeout = runtime.setTimeout(() => finish(false), 1000)
  })
  const afterRender = async () => {
    await nextTick()
    // Two frame boundaries ensure the committed update had a paint opportunity. Hidden documents are discarded by the SDK.
    if (disposed || runtime.document.visibilityState === 'hidden') return false
    if (!await frame()) return false
    if (!disposed && runtime.document.visibilityState !== 'hidden') return frame()
    return false
  }
  const publish = () => {
    if (timer != null || disposed || !debug) return
    timer = runtime.setTimeout(() => {
      timer = null
      sdk.setDebugState({ totalComponents, totalUpdates, componentOverflow: overflow,
        components: [...components.values()].sort((left, right) => right.updates - left.updates || right.instances - left.instances).slice(0, 30).map(row => ({ ...row })) })
    }, 250)
  }
  const componentRow = instance => {
    const name = componentName(instance)
    if (!components.has(name)) {
      if (components.size >= 200) { overflow++; return null }
      components.set(name, { name, instances: 0, updates: 0, lastUpdateMs: 0, maxUpdateMs: 0, reason: '' })
    }
    return components.get(name)
  }
  const hooks = {
    mounted() {
      if (!debug || disposed || ignored(this)) return
      mounted.add(this)
      totalComponents++
      const row = componentRow(this)
      if (row) row.instances++
      publish()
    },
    unmounted() {
      if (!mounted.has(this)) return
      mounted.delete(this)
      totalComponents = Math.max(0, totalComponents - 1)
      const row = components.get(componentName(this))
      if (row) row.instances = Math.max(0, row.instances - 1)
      publish()
    },
    beforeUpdate() { if (debug && !disposed && !ignored(this)) updateStarted.set(this, now()) },
    updated() {
      if (!debug || disposed || ignored(this)) return
      const start = updateStarted.get(this)
      totalUpdates++
      const row = componentRow(this)
      if (row) {
        row.updates++
        row.lastUpdateMs = start == null ? 0 : Math.max(0, now() - start)
        row.maxUpdateMs = Math.max(row.maxUpdateMs, row.lastUpdateMs)
        row.reason = renderReasons.get(this) ?? ''
      }
      updateStarted.delete(this)
      publish()
    },
    renderTriggered(event) {
      if (debug && !disposed && !ignored(this)) renderReasons.set(this, `${String(event.type).slice(0, 20)}:${typeof event.key === 'symbol' ? 'symbol' : String(event.key).slice(0, 60)}`)
    },
  }
  const scanComponents = () => {
    // Explicit activation snapshot only; never scan the component tree every frame/second.
    components.clear()
    totalComponents = 0
    totalUpdates = 0
    overflow = 0
    mounted = new WeakSet()
    const stack = [app._instance?.vnode]
    const visited = new Set()
    let visitedNodes = 0
    while (stack.length && visitedNodes++ < 100000) {
      const vnode = stack.pop()
      if (!vnode || typeof vnode !== 'object' || visited.has(vnode)) continue
      visited.add(vnode)
      if (vnode.component) {
        const proxy = vnode.component.proxy
        if (proxy && ignored(proxy)) continue
        if (proxy) {
          mounted.add(proxy)
          totalComponents++
          const row = componentRow(proxy)
          if (row) row.instances++
        }
        stack.push(vnode.component.subTree)
      } else if (Array.isArray(vnode.children)) {
        for (const child of vnode.children.slice(0, Math.max(0, 100000 - stack.length))) stack.push(child)
      }
      if (vnode.suspense?.activeBranch) stack.push(vnode.suspense.activeBranch)
    }
    if (stack.length) overflow++
    publish()
  }
  const setDebug = value => {
    debug = development && value === true
    sdk.setDebug(debug)
    if (development) app.config.performance = debug ? true : performanceBefore
    if (debug) scanComponents()
    else { components.clear(); mounted = new WeakSet(); totalComponents = 0; totalUpdates = 0; runtime.clearTimeout(timer); timer = null }
  }
  if (development) {
    app.mixin(hooks)
    if (debug) { app.config.performance = true; scanComponents() }
  }
  const removeBefore = router.beforeEach(to => {
    revision++
    pendingRoute?.cancel()
    pendingRoutePath = normalizeRoute(routeTemplate(to))
    pendingRoute = sdk.startRoute(pendingRoutePath)
  })
  const removeAfter = router.afterEach((to, _from, failure) => {
    if (failure) { pendingRoute?.cancel(); pendingRoute = null; return }
    currentRoute = normalizeRoute(routeTemplate(to))
    sdk.setContext({ route: currentRoute, pageSize: 0 })
  })
  const removeError = router.onError(() => { pendingRoute?.cancel(); pendingRoute = null })
  const unsubscribe = development ? sdk.subscribe(snapshot => {
    const enabled = development && snapshot.debug
    if (enabled !== debug) setDebug(enabled)
  }) : () => {}
  const markRouteReady = async (route = currentRoute, extra = {}) => {
    const normalized = normalizeRoute(typeof route === 'string' ? route : routeTemplate(route))
    const pending = pendingRoute
    const routeRevision = revision
    if (!pending || normalized !== pendingRoutePath) return false
    const painted = await afterRender()
    if (disposed || routeRevision !== revision || pending !== pendingRoute) return false
    pendingRoute = null
    if (painted) return pending.end(extra)
    pending.cancel()
    return false
  }
  const measureAction = async (name, fn, context) => {
    const measurement = sdk.startAction(name, context)
    try {
      const result = await fn()
      const painted = await afterRender()
      if (!disposed && painted) measurement.end()
      else measurement.cancel()
      return result
    } catch (error) {
      measurement.cancel()
      throw error
    }
  }
  const measureDom = () => {
    if (!debug || disposed) return null
    const walker = runtime.document.createTreeWalker(runtime.document.documentElement, 1)
    let count = 0
    while (count < 100000 && walker.nextNode()) count++
    sdk.setDebugState({ domNodes: count, domTruncated: count === 100000 })
    return count
  }
  return { markRouteReady, measureAction, setDebug, measureDom,
    dispose: () => {
      if (disposed) return
      disposed = true
      debug = false
      pendingRoute?.cancel()
      runtime.clearTimeout(timer)
      for (const finish of [...pendingFrames]) finish()
      removeBefore()
      removeAfter()
      removeError()
      unsubscribe()
      components.clear()
      if (development) app.config.performance = performanceBefore
    },
  }
}
