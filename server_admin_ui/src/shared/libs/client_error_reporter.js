// 本地队列和服务器事件 ID 共同防重放;接收确认后才清除本地副本.
import { env } from '@/shared/libs/env.js'

const DB_NAME = 'qadmin-observability'
const DB_VERSION = 3
const STORE_NAME = 'client-error-events'
const FALLBACK_KEY = 'qadmin:client-error-queue'
const FALLBACK_PREFIX = FALLBACK_KEY + ':event:'
const MAX_EVENT_COUNT = 200
const MAX_QUEUE_BYTES = 2 * 1024 * 1024
const MAX_BATCH_SIZE = 20
const MAX_BATCH_BYTES = 48 * 1024
const MAX_EVENT_AGE_MS = 7 * 86400000
const SEND_TIMEOUT_MS = 10000
const STORAGE_TIMEOUT_MS = 4000
const encoder = new TextEncoder()
const decoder = new TextDecoder()
const memoryQueue = new Map()
const inFlightIds = new Set()
const observedErrors = new WeakMap()
const debuggedStorageErrors = new WeakSet()
let config = { appName: '', getBase: () => '', release: '' }
let configured = false
let installed = false
let dbPromise = null
let dbRetryAt = 0
let storageWork = Promise.resolve()
let flushPromise = null
let retryTimer = null
let retryTimerAt = 0
let retryDelayMs = 1000
let retryAt = 0
let sessionId = ''
let warningAt = 0

const cap = (value, limit) => {
  const text = String(value ?? '').slice(0, limit)
  const bytes = encoder.encode(text)
  if (bytes.length <= limit) return text
  let end = limit
  while (end > 0 && (bytes[end] & 0xc0) === 0x80) end--
  return decoder.decode(bytes.subarray(0, end))
}
const byteSize = (value) => encoder.encode(JSON.stringify(value)).length
const warn = (message, error, context = error?.indexedDbContext) => {
  if (env.isDev && context) {
    if (debuggedStorageErrors.has(error)) return
    debuggedStorageErrors.add(error)
    console.error('[ClientErrorReporter] ' + message, error, context)
    console.error('[ClientErrorReporter] IndexedDB 打开调用堆栈\n' + context.openStack)
    return
  }
  if (Date.now() - warningAt < 60000) return
  warningAt = Date.now()
  if (context) console.warn('[ClientErrorReporter] ' + message, error ?? '', context)
  else console.warn('[ClientErrorReporter] ' + message, error ?? '')
}
const eventId = () => {
  try { return crypto.randomUUID() } catch { return Date.now().toString(36) + '-' + Math.random().toString(36).slice(2) }
}
export const createClientRequestId = () => eventId()
const getSessionId = () => {
  if (sessionId) return sessionId
  try {
    sessionId = sessionStorage.getItem('qadmin:observability-session') ?? eventId()
    sessionStorage.setItem('qadmin:observability-session', sessionId)
  } catch { sessionId = eventId() }
  return sessionId
}
const safePath = (value) => {
  try { return cap(new URL(String(value ?? ''), location.href).pathname, 512) }
  catch { return cap(String(value ?? '').split(/[?#]/, 1)[0], 512) }
}
const originOf = (value) => {
  try { return new URL(String(value ?? ''), location.href).origin } catch { return '' }
}
const safeMetadata = (value) => {
  const result = {}
  if (value && typeof value === 'object') {
    for (const [key, item] of Object.entries(value).slice(0, 20)) {
      if (typeof item === 'string') result[cap(key, 64)] = cap(item, 512)
      else if (item == null || typeof item === 'boolean' || typeof item === 'number' && Number.isFinite(item)) result[cap(key, 64)] = item
    }
  }
  while (byteSize(result) > 3500) { const names = Object.keys(result); delete result[names[names.length - 1]] }
  return result
}
const errorDetails = (error) => ({
  message: cap(error?.message ?? error?.reason ?? error?.error?.message ?? (error == null ? '' : String(error)), 4000),
  stack: cap(error?.stack, 12000),
  name: cap(error?.name, 64),
})
const boundedNumber = (value, max) => {
  const number = Number(value)
  return Number.isFinite(number) ? Math.min(max, Math.max(0, Math.trunc(number))) : undefined
}
const expired = (row) => !Number.isFinite(row.createdAt) || Date.now() - row.createdAt > MAX_EVENT_AGE_MS
const payload = (row) => {
  const result = {}
  for (const key of ['eventId','occurredAt','type','message','stack','path','route','method','status','code','durationMs','traceId','clientRequestId','release','sessionId','userAgent','metadata']) {
    if (row[key] != null) result[key] = row[key]
  }
  return result
}
const normalizeStored = (row, storageKey) => {
  if (!row || typeof row !== 'object' || expired(row)) return null
  const legacyId = ['legacy', row.sessionId ?? '', row.clientRequestId ?? row.createdAt, row.id ?? storageKey ?? ''].join('-')
  return {
    ...payload(row),
    eventId: cap(row.eventId || legacyId.replace(/[^A-Za-z0-9:_-]/g, '_'), 128),
    occurredAt: row.occurredAt ?? row.createdAt,
    metadata: safeMetadata(row.metadata),
    createdAt: row.createdAt,
    storageKey,
  }
}

const openDb = () => {
  if (dbPromise) return dbPromise
  if (Date.now() < dbRetryAt || !globalThis.indexedDB) return Promise.reject(new Error('IndexedDB 暂不可用'))
  const requestId = eventId()
  const startedAt = Date.now()
  const startedVisibility = document.visibilityState
  const openingError = env.isDev ? new Error('IndexedDB 打开调用') : null
  let phase = 'opening'
  let oldVersion
  let request
  let requestPending = false
  const context = (extra = {}) => ({
    requestId, database: DB_NAME, targetVersion: DB_VERSION,
    app: config.appName, release: config.release,
    origin: location.origin, path: safePath(location.href),
    startedAt: new Date(startedAt).toISOString(), elapsedMs: Date.now() - startedAt,
    phase, requestPending, requestState: request?.readyState ?? 'not_created', oldVersion,
    startedVisibility, visibility: document.visibilityState, timeoutMs: STORAGE_TIMEOUT_MS,
    ...(openingError ? { openStack: openingError.stack } : {}),
    ...extra,
  })
  const log = (stage, extra) => console.debug('[ClientErrorReporter] IndexedDB stage=' + stage, context(extra))
  log('start')
  dbPromise = new Promise((resolve, reject) => {
    let settled = false
    request = indexedDB.open(DB_NAME, DB_VERSION)
    requestPending = true
    const fail = (error) => {
      if (settled) return
      settled = true
      clearTimeout(timer)
      reject(error)
    }
    const timer = setTimeout(() => {
      log('timeout', { timeoutOverrunMs: Math.max(0, Date.now() - startedAt - STORAGE_TIMEOUT_MS) })
      fail(new Error('IndexedDB 打开超时'))
    }, STORAGE_TIMEOUT_MS)
    request.onblocked = (event) => {
      phase = 'blocked'
      oldVersion = event.oldVersion
      log('blocked', { newVersion: event.newVersion })
      fail(new Error('IndexedDB 升级被其他页面阻塞'))
    }
    request.onupgradeneeded = (event) => {
      phase = 'upgrading'
      oldVersion = event.oldVersion
      log('upgrade', { newVersion: event.newVersion })
      const store = request.result.objectStoreNames.contains(STORE_NAME)
        ? request.transaction.objectStore(STORE_NAME)
        : request.result.createObjectStore(STORE_NAME, { keyPath: 'id', autoIncrement: true })
      if (!store.indexNames.contains('createdAt')) store.createIndex('createdAt', 'createdAt')
    }
    request.onsuccess = () => {
      clearTimeout(timer)
      requestPending = false
      phase = 'ready'
      const db = request.result
      log('success', { version: db.version, recoveredAfterFallback: settled })
      const connectionPromise = Promise.resolve(db)
      dbPromise = connectionPromise
      dbRetryAt = 0
      const invalidate = () => {
        if (dbPromise === connectionPromise) dbPromise = null
      }
      db.onversionchange = (event) => {
        phase = 'closing'
        log('versionchange', { newVersion: event.newVersion })
        db.close()
        invalidate()
      }
      db.onclose = () => { phase = 'closed'; log('close'); invalidate() }
      if (settled) { schedule(0); return }
      settled = true
      resolve(db)
    }
    request.onerror = () => {
      clearTimeout(timer)
      requestPending = false
      phase = 'failed'
      log('error', { error: request.error, afterFallback: settled })
      if (settled) {
        dbPromise = null
        dbRetryAt = Date.now() + 60000
        warn('IndexedDB 打开失败,继续使用本地副本', request.error, context())
        return
      }
      fail(request.error)
    }
  }).catch((error) => {
    // 超时不会取消浏览器打开请求,保留同一请求直到成功或失败,避免重复排队.
    if (!requestPending) dbPromise = null
    dbRetryAt = Date.now() + 60000
    const failure = new Error(error?.message ?? 'IndexedDB 打开失败', { cause: error })
    failure.indexedDbContext = context({ errorName: error?.name })
    throw failure
  })
  return dbPromise
}

const transact = async (operation) => {
  const db = await openDb()
  return new Promise((resolve, reject) => {
    const transaction = db.transaction(STORE_NAME, 'readwrite')
    const output = { rows: [] }
    const timer = setTimeout(() => { transaction.abort(); reject(new Error('IndexedDB 操作超时')) }, STORAGE_TIMEOUT_MS)
    transaction.oncomplete = () => { clearTimeout(timer); resolve(output.rows) }
    transaction.onerror = transaction.onabort = () => { clearTimeout(timer); reject(transaction.error ?? new Error('IndexedDB 操作中断')) }
    operation(transaction.objectStore(STORE_NAME), output)
  })
}

// 按时间游标清理,不把历史队列 getAll 到内存;保留最多 200 条/2 MiB.
const readIdb = (insertion) => transact((store, output) => {
  let bytes = insertion ? byteSize(payload(insertion)) : 0
  let count = insertion ? 1 : 0
  const cursorRequest = store.index('createdAt').openCursor(null, 'prev')
  cursorRequest.onsuccess = () => {
    const cursor = cursorRequest.result
    if (!cursor) {
      if (insertion) store.put({ ...payload(insertion), id: insertion.eventId, createdAt: insertion.createdAt })
      return
    }
    if (insertion && (cursor.primaryKey === insertion.eventId || cursor.value.eventId === insertion.eventId)) {
      if (cursor.primaryKey !== insertion.eventId) cursor.delete()
      cursor.continue()
      return
    }
    const row = normalizeStored(cursor.value, cursor.primaryKey)
    const size = row ? byteSize(payload(row)) : 0
    if (!row || count >= MAX_EVENT_COUNT || bytes + size > MAX_QUEUE_BYTES) {
      cursor.delete()
      if (row) { memoryQueue.delete(row.eventId); warn('本地错误队列达到上限,淘汰最旧记录') }
    } else {
      count++
      bytes += size
      output.rows.push(row)
    }
    cursor.continue()
  }
})

const readFallback = () => {
  const rows = []
  try {
    const legacyText = localStorage.getItem(FALLBACK_KEY)
    let legacy = []
    try { legacy = JSON.parse(legacyText ?? '[]') } catch { localStorage.removeItem(FALLBACK_KEY) }
    if (Array.isArray(legacy)) for (const [index, row] of legacy.entries()) {
      const value = normalizeStored(row, 'legacy-' + index)
      if (value) rows.push({ ...value, fallbackKey: FALLBACK_KEY })
    }
    const keys = []
    for (let index = 0; index < localStorage.length; index++) {
      const key = localStorage.key(index)
      if (key?.startsWith(FALLBACK_PREFIX)) keys.push(key)
    }
    for (const key of keys) {
      try {
        const row = normalizeStored(JSON.parse(localStorage.getItem(key)), key)
        if (row) rows.push({ ...row, fallbackKey: key })
        else localStorage.removeItem(key)
      } catch { localStorage.removeItem(key) }
    }
    rows.sort((left, right) => right.createdAt - left.createdAt)
    let bytes = 0
    const kept = []
    for (const row of rows) {
      const size = byteSize(payload(row))
      if (kept.length < MAX_EVENT_COUNT && bytes + size <= MAX_QUEUE_BYTES) { kept.push(row); bytes += size }
      else if (row.fallbackKey !== FALLBACK_KEY) localStorage.removeItem(row.fallbackKey)
    }
    if (legacyText != null) {
      const valid = kept.filter((row) => row.fallbackKey === FALLBACK_KEY).map((row) => ({ ...payload(row), createdAt: row.createdAt }))
      if (!valid.length) localStorage.removeItem(FALLBACK_KEY)
      else {
        const value = JSON.stringify(valid)
        if (value !== legacyText) localStorage.setItem(FALLBACK_KEY, value)
      }
    }
    return kept
  } catch (error) { warn('localStorage 不可用,使用有界内存队列', error); return [] }
}

const pruneMemory = () => {
  let bytes = 0
  const newest = [...memoryQueue.values()].sort((left, right) => right.createdAt - left.createdAt)
  let kept = 0
  for (const row of newest) {
    const size = byteSize(payload(row))
    if (expired(row) || kept >= MAX_EVENT_COUNT || bytes + size > MAX_QUEUE_BYTES) memoryQueue.delete(row.eventId)
    else { bytes += size; kept++ }
  }
}
const withStorage = (operation) => {
  const pending = storageWork.then(operation)
  storageWork = pending.catch((error) => warn('本地错误存储失败', error))
  return pending
}
const persist = (row) => withStorage(async () => {
    if (!memoryQueue.has(row.eventId)) return
    try { await readIdb(row) }
    catch (error) {
      warn('IndexedDB 写入失败,使用本地存储副本', error)
      try {
        readFallback()
        localStorage.setItem(FALLBACK_PREFIX + row.eventId, JSON.stringify({ ...payload(row), createdAt: row.createdAt }))
        readFallback()
      } catch (fallbackError) { warn('本地存储写入失败,保留内存副本', fallbackError) }
    }
  })

const readQueue = () => withStorage(async () => {
  let stored = []
  try { stored = await readIdb() } catch (error) { warn('IndexedDB 读取失败,读取本地副本', error) }
  const byId = new Map()
  for (const row of [...readFallback(), ...stored, ...memoryQueue.values()]) {
    if (!expired(row)) byId.set(row.eventId, { ...byId.get(row.eventId), ...row })
  }
  const rows = [...byId.values()].sort((left, right) => left.createdAt - right.createdAt)
  for (const row of rows) memoryQueue.set(row.eventId, row)
  pruneMemory()
  return rows.filter((row) => memoryQueue.has(row.eventId))
})

const removeAcknowledged = async (rows) => {
  const ids = new Set(rows.map((row) => row.eventId))
  for (const id of ids) memoryQueue.delete(id)
  await withStorage(async () => {
  try {
    await transact((store) => {
      for (const row of rows) store.delete(row.storageKey ?? row.eventId)
      for (const row of rows) if (row.storageKey != null && row.storageKey !== row.eventId) store.delete(row.eventId)
    })
  } catch (error) { warn('本地确认记录清理失败,后续重放由服务器去重', error) }
  try {
    for (const row of rows) localStorage.removeItem(FALLBACK_PREFIX + row.eventId)
    const legacy = JSON.parse(localStorage.getItem(FALLBACK_KEY) ?? '[]')
    if (Array.isArray(legacy)) {
      localStorage.setItem(FALLBACK_KEY, JSON.stringify(legacy.filter((row, index) => {
        const normalized = normalizeStored(row, 'legacy-' + index)
        return normalized && !ids.has(normalized.eventId)
      })))
    }
  } catch (error) { warn('本地存储确认记录清理失败', error) }
  })
}

const batchOf = (rows, includeEnriching = false) => {
  const batch = []
  let bytes = 32
  for (const row of rows) {
    if (inFlightIds.has(row.eventId)) continue
    if (row.enriching && !includeEnriching) continue
    const size = byteSize(payload(row)) + 1
    if (batch.length >= MAX_BATCH_SIZE || bytes + size > MAX_BATCH_BYTES) break
    bytes += size
    batch.push(row)
  }
  return batch
}
const endpoint = () => String(config.getBase()).replace(/\/+$/, '') + '/monitor/errors/client-events'
const schedule = (delay) => {
  if (!configured) return
  const due = Math.max(Date.now() + delay, retryAt)
  if (retryTimer != null && retryTimerAt <= due) return
  clearTimeout(retryTimer)
  retryTimerAt = due
  retryTimer = setTimeout(() => {
    retryTimer = null
    retryTimerAt = 0
    void flushClientErrorQueue()
  }, Math.max(0, due - Date.now()))
}
const send = async () => {
  const rows = batchOf(await readQueue())
  if (!rows.length) return
  for (const row of rows) inFlightIds.add(row.eventId)
  const controller = new AbortController()
  const timer = setTimeout(() => controller.abort(), SEND_TIMEOUT_MS)
  let nextDelay = retryDelayMs
  try {
    const response = await fetch(endpoint(), {
      method: 'POST', headers: { 'Content-Type': 'application/json' },
      credentials: 'same-origin', body: JSON.stringify({ events: rows.map(payload) }), signal: controller.signal,
    })
    if (!response.ok) {
      const retryAfter = Number(response.headers.get('retry-after'))
      if (Number.isFinite(retryAfter) && retryAfter > 0) nextDelay = Math.min(300000, retryAfter * 1000)
      throw new Error('错误接收接口 HTTP ' + response.status)
    }
    const result = await response.json()
    if (result?.code !== 200 || !Array.isArray(result?.data?.acceptedEventIds)) throw new Error('错误接收确认格式无效')
    const acknowledged = new Set(result.data.acceptedEventIds)
    const accepted = rows.filter((row) => acknowledged.has(row.eventId))
    if (!accepted.length) throw new Error('未收到本批错误事件的接收确认')
    await removeAcknowledged(accepted)
    retryDelayMs = 1000
    retryAt = 0
    nextDelay = 500
  } catch (error) {
    warn('错误上报未确认,保留本地记录等待重试', error)
    retryDelayMs = Math.min(60000, Math.max(2000, retryDelayMs * 2))
    nextDelay = Math.max(nextDelay, retryDelayMs)
    retryAt = Date.now() + nextDelay
  } finally {
    clearTimeout(timer)
    for (const row of rows) inFlightIds.delete(row.eventId)
    schedule(nextDelay + Math.floor(Math.random() * 500))
  }
}

export const flushClientErrorQueue = () => {
  if (!configured || flushPromise) return flushPromise ?? Promise.resolve()
  if (Date.now() < retryAt) { schedule(0); return Promise.resolve() }
  // onLine 只作为恢复提示;实际可用性以有超时的请求结果为准.
  flushPromise = (async () => {
    if (globalThis.navigator?.locks?.request) {
      await navigator.locks.request('qadmin-client-error-upload', { ifAvailable: true }, async (lock) => {
        if (lock) await send()
        else schedule(1000)
      })
    } else await send()
  })().catch((error) => { warn('错误队列处理失败', error); schedule(5000) }).finally(() => { flushPromise = null })
  return flushPromise
}

export const reportClientError = (input = {}) => {
  try {
    const original = input.error ?? input.reason
    if (original && typeof original === 'object' && !input.clientRequestId) {
      const seenAt = observedErrors.get(original)
      if (seenAt != null && Date.now() - seenAt < 500) return false
      observedErrors.set(original, Date.now())
    }
    const details = errorDetails(original)
    const now = Date.now()
    const row = {
      eventId: input.eventId ?? eventId(), occurredAt: now, type: cap(input.type ?? 'runtime_error', 64),
      message: cap(input.message ?? details.message, 4000), stack: cap(input.stack ?? details.stack, 12000),
      path: safePath(input.path ?? input.url ?? location.href),
      route: cap(input.route ?? location.pathname, 256), method: cap(input.method, 16),
      status: boundedNumber(input.status, 65535), code: boundedNumber(input.code, 65535),
      durationMs: boundedNumber(input.durationMs, 4294967295),
      traceId: cap(input.traceId, 128), clientRequestId: cap(input.clientRequestId, 128),
      release: cap(input.release ?? config.release, 128), sessionId: getSessionId(),
      userAgent: cap(navigator.userAgent, 512),
      metadata: safeMetadata({ ...input.metadata, app: config.appName || (location.pathname.startsWith('/admin') ? 'admin' : 'client'), online: navigator.onLine, errorName: details.name }),
      createdAt: now,
    }
    memoryQueue.set(row.eventId, row)
    pruneMemory()
    void persist(row).then(() => schedule(500))
    return true
  } catch (error) { warn('错误事件构造失败', error); return false }
}

export const reportApiError = (input = {}) => reportClientError({
  ...input, type: input.type ?? 'api_error',
  message: input.message || errorDetails(input.error).message || ('HTTP ' + (input.status ?? 0)),
  metadata: { ...input.metadata, requestOrigin: originOf(input.path ?? input.url) },
})

// 原始 Response 调用面只旁路读取有界错误摘要,保持业务流和正文消费不变.
export const reportFetchApiError = (response, input) => {
  const id = eventId()
  reportApiError({ ...input, eventId: id, status: response.status, traceId: response.headers.get('X-Request-Id'), message: 'HTTP ' + response.status + ' ' + response.statusText })
  const row = memoryQueue.get(id)
  if (!row) return
  let reader
  try { reader = response.clone().body?.getReader() } catch { return }
  if (!reader) return
  row.enriching = true
  let timer
  const timeout = new Promise((resolve) => { timer = setTimeout(() => resolve(null), 1500) })
  const preview = (async () => {
    const previewDecoder = new TextDecoder()
    let text = ''
    let bytes = 0
    while (bytes < 4096) {
      const result = await reader.read()
      if (result.done) break
      const chunk = result.value.subarray(0, 4096 - bytes)
      bytes += chunk.length
      text += previewDecoder.decode(chunk, { stream: true })
    }
    try { return JSON.parse(text) } catch { return null }
  })()
  void Promise.race([preview, timeout]).then((json) => {
    if (json && !inFlightIds.has(id) && memoryQueue.has(id)) {
      const message = json.msg ?? json.message ?? json.error?.message
      if (message) row.message = cap(Array.isArray(message) ? message.join('\n') : message, 4000)
      row.code = boundedNumber(json.code, 65535)
    }
  }).catch((error) => warn('错误响应摘要读取失败', error)).finally(() => {
    clearTimeout(timer)
    void reader.cancel().catch(() => {})
    row.enriching = false
    if (memoryQueue.has(id)) void persist(row).then(() => schedule(500))
  })
}

const flushAtHide = () => {
  if (!configured || !navigator.sendBeacon) return
  const rows = batchOf([...memoryQueue.values()].filter((row) => !expired(row)), true)
  if (!rows.length) return
  try {
    navigator.sendBeacon(endpoint(), new Blob([JSON.stringify({ events: rows.map(payload) })], { type: 'application/json' }))
    // Beacon 只表示浏览器排队,保留副本,下次正常请求确认或由服务端去重.
  } catch (error) { warn('页面离开时上报未排队,保留本地副本', error) }
}

export const configureClientErrorReporter = (options = {}) => {
  config = { ...config, ...options }
  configured = true
  if (!installed && typeof window !== 'undefined') {
    installed = true
    window.addEventListener('error', (event) => {
      const resource = event.target !== window && !!event.target?.tagName
      const path = resource ? event.target.src ?? event.target.href : event.filename
      const layout = event.message?.startsWith('ResizeObserver loop')
      reportClientError({
        type: layout ? 'layout_warning' : resource ? 'resource_error' : 'uncaught_error',
        error: event.error,
        message: event.message || (resource ? '资源加载失败: ' + event.target.tagName + ' ' + safePath(path) : '浏览器运行时错误'),
        path: resource ? path : location.pathname,
        metadata: { tag: resource ? event.target.tagName : '', filename: safePath(event.filename), line: event.lineno, column: event.colno, resourceOrigin: resource ? originOf(path) : '' },
      })
    }, true)
    window.addEventListener('unhandledrejection', (event) => {
      if (event.reason?.name !== 'AbortError') reportClientError({ type: 'unhandled_rejection', error: event.reason })
    })
    window.addEventListener('online', () => { retryDelayMs = 1000; retryAt = 0; clearTimeout(retryTimer); retryTimer = null; schedule(0) })
    document.addEventListener('visibilitychange', () => {
      if (document.visibilityState === 'hidden') flushAtHide()
      else schedule(0)
    })
    window.addEventListener('pagehide', flushAtHide)
    const previous = options.appInstance?.config.errorHandler
    if (options.appInstance) options.appInstance.config.errorHandler = (error, instance, info) => {
      reportClientError({ type: 'vue_error', error, metadata: { info: cap(info, 512), component: cap(instance?.$options?.name, 128) } })
      if (previous) previous(error, instance, info)
      else console.error(error)
    }
    options.router?.onError((error, to) => reportClientError({ type: 'router_error', error, route: to?.path }))
  }
  schedule(0)
}
