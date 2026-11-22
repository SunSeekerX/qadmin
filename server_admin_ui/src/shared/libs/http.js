import { createClientRequestId, reportApiError } from './client_error_reporter.js'
import { captureFrontendContext, recordFrontendHttp } from './frontend_observability.js'
// 基于原生 fetch 的请求封装，替代 axios（移植自同源 llysc）
// 配置接口：{ url, method, params, data, headers, timeout, responseType, signal }

const defaultSerializeParams = (params) => {
  const entries = Object.entries(params).filter(([, v]) => v != null)
  return entries.length ? new URLSearchParams(entries).toString() : ''
}

export const createHttp =
  ({ baseURL, timeout = 30000, serializeParams, onRequest, onResponse } = {}) =>
  async (config) => {
    const { url, method = 'GET', params, data, headers: rawHeaders = {}, timeout: reqTimeout, responseType, signal } = config
    const startedAt = performance.now()
    const performanceContext = captureFrontendContext()
    let performancePhase = 'complete'
    let performanceStatus = 0
    let clientRequestId = createClientRequestId()
    let response = null
    let reported = false
    const base = typeof baseURL === 'function' ? baseURL() : baseURL || ''

    // 拼接 URL + 查询参数
    let fullUrl = base + url
    if (params) {
      const serialize = serializeParams || defaultSerializeParams
      const qs = serialize(params)
      if (qs) fullUrl += (fullUrl.includes('?') ? '&' : '?') + qs
    }

    // 分离配置标记和真实请求头
    const configFlags = {}
    const headers = {}
    const reservedFlags = new Set(['isToken', 'repeatSubmit'])
    for (const [k, v] of Object.entries(rawHeaders)) {
      if (reservedFlags.has(k)) configFlags[k] = v
      else headers[k] = v
    }

    const providedRequestId = Object.entries(headers).find(([name]) => name.toLowerCase() === 'x-client-request-id')?.[1]
    if (providedRequestId) clientRequestId = providedRequestId
    else headers['X-Client-Request-Id'] = clientRequestId
    const report = (json, error) => {
      if (reported || config.reportError === false || url.endsWith('/monitor/errors/client-events') || error?.name === 'AbortError') return
      reported = true
      const message = error?.message ?? json?.msg ?? json?.message ?? `HTTP ${response?.status}`
      reportApiError({ method, path: fullUrl, status: response?.status ?? (error?.name === 'TimeoutError' ? 408 : 0), code: Number.isInteger(json?.code) ? json.code : undefined, message: Array.isArray(message) ? message.join('\n') : message, error, clientRequestId, traceId: response?.headers.get('X-Request-Id'), durationMs: performance.now() - startedAt })
    }

    // 请求体
    const init = { method, headers }
    if (data && method !== 'GET') {
      if (data instanceof FormData) {
        init.body = data
      } else if (typeof data === 'string') {
        init.body = data
        if (!headers['Content-Type']) headers['Content-Type'] = 'application/x-www-form-urlencoded'
      } else {
        init.body = JSON.stringify(data)
        if (!headers['Content-Type']) headers['Content-Type'] = 'application/json'
      }
    }

    if (onRequest) onRequest(config, init, configFlags)

    // 超时控制 + 外部取消
    const controller = new AbortController()
    const timer = setTimeout(() => controller.abort(new DOMException('timeout', 'TimeoutError')), reqTimeout || timeout)
    if (signal) {
      signal.addEventListener(
        'abort',
        () => {
          const reason = signal.reason instanceof Error ? signal.reason : new DOMException('aborted', 'AbortError')
          controller.abort(reason)
        },
        { once: true },
      )
    }
    init.signal = controller.signal

    try {
      const res = await fetch(fullUrl, init)
      response = res
      clearTimeout(timer)

      // 原始 Response（流式/SSE 场景）
      if (responseType === 'response') { performancePhase = 'headers'; if (!res.ok) report(); return res }

      // 二进制响应：非 2xx 时仍走 onResponse 处理错误
      if (responseType === 'blob' || responseType === 'arraybuffer') {
        // 二进制非 2xx：错误体是后端 JSON（{ code, msg, errCode }），读出来交给 onResponse，保留 i18n msg 与 errCode
        if (!res.ok) {
          const text = await res.text().catch(() => '')
          let errJson
          try { errJson = JSON.parse(text) } catch { errJson = { code: res.status, data: null, msg: text || res.statusText } }
          report(errJson)
          return onResponse ? onResponse(res, errJson, config) : Promise.reject(errJson)
        }
        return responseType === 'blob' ? await res.blob() : await res.arrayBuffer()
      }

      const text = await res.text()
      let json
      try {
        json = JSON.parse(text)
      } catch {
        json = { code: res.status, data: null, msg: text }
      }

      if (!res.ok || Number.isInteger(json?.code) && json.code >= 400) { performancePhase = 'error'; report(json) }
      if (onResponse) return onResponse(res, json, config)
      return json
    } catch (e) {
      performancePhase = e.name === 'AbortError' ? 'cancelled' : 'error'
      performanceStatus = e.name === 'TimeoutError' ? 408 : 0
      report(undefined, e)
      clearTimeout(timer)
      if (responseType === 'response') throw e
      const isAbort = e.name === 'AbortError'
      const isTimeout = e.name === 'TimeoutError'
      const status = isAbort || isTimeout ? 408 : 0
      const msg = isAbort ? '请求已取消' : isTimeout ? '请求超时' : '请求失败'
      const result = { code: status, data: null, msg, abortType: isAbort ? 'abort' : isTimeout ? 'timeout' : undefined }
      if (onResponse) return onResponse(null, result, config)
      return result
    } finally {
      recordFrontendHttp({ ...performanceContext, durationMs: performance.now() - startedAt, path: config.performancePath || fullUrl, method, status: response?.status ?? performanceStatus, phase: performancePhase, requestId: clientRequestId, traceId: response?.headers.get('X-Request-Id') })
    }
  }
