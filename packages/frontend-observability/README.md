# Browser performance SDK

`@llysc/frontend-observability` is a framework-independent ESM package. The Vue adapter receives Vue's `nextTick`; it does not install Vue or depend on llysc source paths. Build with a bundler such as Vite. Install this directory with pnpm `file:` during monorepo development, or run `pnpm pack` and install the tarball in another project. Publishing is a separate operation.

```js
import { createFrontendObservability } from '@llysc/frontend-observability'
import { installVueObservability } from '@llysc/frontend-observability/vue'
import { nextTick } from 'vue'

const telemetry = createFrontendObservability({
  project: 'example', app: 'admin', environment: 'production', release: 'build-hash',
  endpoint: '/api/monitor/frontend/events', sampleRate: 1,
})
const vueTelemetry = installVueObservability({ app, router, sdk: telemetry, nextTick, development: false })

// After the page's critical data and state updates are committed:
await vueTelemetry.markRouteReady(router.currentRoute.value)

// Includes data loading and a completed Vue update/paint opportunity:
await vueTelemetry.measureAction('accounts.filter', async () => {
  rows.value = await loadRows()
}, { pageSize: 100 })
```

Register the project and collector origins in the administrator configuration. Project IDs are public routing identifiers, not credentials. The package does not install admin API keys or implement administrator authentication. Different applications use separate `app` values and stable route templates. Avoid putting user IDs, search terms or credentials in action names or route templates. Action names use stable ASCII identifiers such as `accounts.filter`; unsupported characters become underscores. UTF-8 field limits and collector identifier rules are applied before batching. TypeScript declarations are included without adding a Vue dependency.

Supply `normalizeRequestPath(pathname, method)` for application-specific API templates, especially share/invite tokens and names embedded in paths. The default fallback only recognizes numeric IDs, long hex values and UUIDs; it cannot infer every application's confidential path segments. This callback receives no query or hash. Source-map script paths are separate and are never passed through request-template normalization.

## API

`createFrontendObservability({project, app, environment, release, endpoint, sampleRate?, debug?, enabled?, onError?})` starts collection without blocking mounting. `endpoint` can be a getter when the application can switch backend. `ready` resolves after Web Vitals registration. Constructor configuration mistakes throw; transport failure never rejects `flush()` or business calls.

- `setContext({route,pageSize})`: current SPA route template and rendered page size.
- `getContext()`: lightweight `{route,pageSize}` snapshot for high-frequency HTTP/action capture; it never copies debug history.
- `startAction(name, context?)`, `startRoute(route, context?)`: return `{end(extra?),cancel()}`. Call `end` only after the relevant work is finished. Measures crossing a hidden-tab interval are discarded.
- `recordHttp({durationMs,path,method,status,phase,requestId,traceId,durationParts})`: instrument the existing HTTP boundary. `phase` is `complete`, `headers`, `error` or `cancelled`. Ordinary completed body reads and errors are baseline samples; cancelled/header-only stream measurements are diagnostic, so they do not distort completed-request percentiles. Requests to the telemetry endpoint are excluded. No fetch monkey patching or body cloning occurs.
- `record(metric,value,context?)`: explicit custom measurements using the contract metric enum. Values are nonnegative numbers. `durationParts` accepts numeric fields only; `attribution` is a bounded allowlist. User-provided text must never be passed as labels.
- `snapshot()`, `subscribe(listener)`: bounded diagnostics including sampling, supported browser entries, latest 50 events when debug is enabled, queue size, drops and transport failures. Subscription returns an unsubscribe function.
- `setDebug(bool)`: enable/disable local recent event inspection. Production does not install Vue's component hooks.
- `flush()`: one bounded POST; resolves `true` after the collector confirms the batch, otherwise `false`. Remaining rows drain in subsequent batches.
- `dispose()`: remove owned listeners/observers/timers, abort owned upload, clear queues. Call `await flush()` first if a component-hosted application wants a best-effort final send. Page-level SDK instances are normally created once.

Vue adapter methods: `markRouteReady(route?, extra?)`, `measureAction(name, fn, context?)`, `setDebug(bool)`, `measureDom()`, `dispose()`. Route guards begin measurements but never label navigation completion as content readiness. Successful data-only pages without a readiness call intentionally have no `route_ready` metric. The adapter propagates business exceptions unchanged and excludes failed actions from successful completion samples.

`development:true` installs inactive lightweight Vue hooks; detailed recording and `app.config.performance` activate only with debug. Enabling debug takes one bounded live-component snapshot. DOM count is explicitly requested with `measureDom`, never scanned continuously. Update duration spans `beforeUpdate` to `updated` and can include descendant work; it is not exclusive CPU time. Component counts cover the active rendered tree and tracked mounts, not a complete heap census or every inactive KeepAlive cache entry. Vue debug hook reasons use property names only, not values. The diagnostic panel and descendants are excluded using `ignoredComponents` (defaults include `PerformanceDebugPanel` and `performance_debug_panel`), preventing self-observation feedback. Vue mixins cannot be removed from an existing app; adapter disposal makes these hooks inert and restores performance configuration. A readiness paint wait times out after one second per frame and discards the measurement rather than blocking the business promise indefinitely or claiming an unobserved paint.

## Sampling and lifecycle

Production defaults: admin 100%, other apps 10%; development 100%. Session storage preserves sampling across reloads. Storage denial falls back to one in-memory session. `sampleRate:0` disables baseline sampling while retaining capped slow diagnostics. Slow events outside baseline sampling are explicitly `diagnostic`, with at most 20 per minute per page; they must never be used for population percentiles.

Web Vitals use the official `web-vitals/attribution` module. Its metric ID plus a page ID stays stable across updates, as do the occurrence time and document route. A newer snapshot replaces the older value in the upload queue and collector. All baseline Web Vitals belong to the document's initial route, supplied as `options.route` (resolve the initial URL to a safe router template before constructing the SDK). They do not use the SPA route current when an idle callback eventually fires. A persisted `pageshow` starts a restored document navigation: new metric IDs use the currently restored route, while existing IDs keep their original route and occurrence time. The shared Web Vitals bridge registers its restoration callback before the library's capture listeners, including its synchronous restored TTFB report. Page size for document metrics is zero/not specified. SPA readiness, actions and foreground LoAF/long-task events carry their own route context; the package does not claim route-level INP. The SDK sends no DOM selectors or input text from attribution. The library owns its page-lifecycle observers and does not expose a disconnect API: one module-level registration is shared, and SDK disposal removes its subscription. Browser support is explicit; absent metrics are not reported as zero.

Long task and LoAF observation applies only while foregrounded. LoAF can expose script/function and forced-layout timings, not exact Vue component attribution. `attribution.script` retains the exact pathname (including hashed asset names, without origin/query/hash) and `attribution.charPosition` retains an available nonnegative, zero-based UTF-16 script offset for offline source-map resolution. Memory, CPU utilization and FPS are not claimed as cross-browser RUM metrics. The production Vue adapter does not subscribe to the debug snapshot stream.

## Transport and overhead

Best-effort in-memory queue: 200 events / 256 KiB, 30-minute pending age, batches up to 50 events / 48 KiB including envelope. Queue overflow drops oldest pending data and increments an observable counter. Requests have an 8-second timeout, bounded exponential retry and keepalive. A hidden/pagehide event triggers a flush after synchronous Web Vitals callbacks. Unloading delivery is not guaranteed, and a large remaining queue may be lost. All batches use raw fetch with `credentials:omit`; the server verifies registered origins and applies rate/body limits. No request/response bodies, query strings, input values, tokens, full DOM or session replay are recorded.

Explicitly permit the collector in CSP `connect-src` and configure collector CORS for registered cross-project origins. Self-hosted collectors must retain authentication on administration endpoints; public write-only telemetry ingestion is not an administration API.

## Tests

Use Windows Node LTS and `pnpm test` in this package. Deterministic Node tests inject browser clocks, storage, observers and transport (`runtime`, `loadVitals`, `vitals:false` are integration/test hooks). Run actual browser checks through the repository's managed browser entrypoint, not standalone browser processes.
