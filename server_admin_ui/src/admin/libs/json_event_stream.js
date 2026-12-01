import request from '@/admin/libs/request.js'
import { createRealtimeUpdater } from '@/shared/libs/realtime_flash.js'

export const readJsonEventStreamApi = async (config, { signal, timeoutMs, idleTimeoutMs, onEvent }) => {
  if (signal?.aborted) throw signal.reason ?? new DOMException('已取消', 'AbortError')
  const controller = new AbortController()
  const abort = () => controller.abort(signal.reason ?? new DOMException('已取消', 'AbortError'))
  signal?.addEventListener('abort', abort, { once: true })
  const timer = timeoutMs > 0 ? setTimeout(() => controller.abort(new DOMException('进度连接超时', 'TimeoutError')), timeoutMs) : undefined
  let idleTimer
  const renewIdle = () => {
    clearTimeout(idleTimer)
    if (idleTimeoutMs > 0) idleTimer = setTimeout(() => controller.abort(new DOMException('进度连接心跳超时', 'TimeoutError')), idleTimeoutMs)
  }
  let reader
  const cancelReader = () => {
    reader?.cancel(controller.signal.reason).catch(error => {
      if (error !== controller.signal.reason && !['AbortError', 'TimeoutError'].includes(error?.name)) console.error('[json_event_stream] cancel reader', error)
    })
  }
  controller.signal.addEventListener('abort', cancelReader, { once: true })
  try {
    const response = await request({
      ...config,
      headers: { ...config.headers, Accept: 'text/event-stream' },
      responseType: 'response',
      signal: controller.signal,
    })
    reader = response.body?.getReader()
    if (controller.signal.aborted) cancelReader()
    renewIdle()
    const contentType = response.headers.get('content-type')?.split(';')[0].trim().toLowerCase()
    if (!response.ok || !response.body || contentType !== 'text/event-stream') {
      let message = `进度接口 HTTP ${response.status}, 未返回事件流`
      let status = response.status
      if (contentType === 'application/json' && reader) {
        const decoder = new TextDecoder()
        let text = ''
        while (true) {
          const chunk = await reader.read()
          controller.signal.throwIfAborted()
          renewIdle()
          text += chunk.done ? decoder.decode() : decoder.decode(chunk.value, { stream: true })
          if (text.length > 4 * 1024 * 1024) throw new Error('进度错误响应过大')
          if (chunk.done) break
        }
        const body = JSON.parse(text)
        message = String(body?.msg || body?.message || message)
        if (body?.code === 401 || body?.code === 403) status = body.code
        else if (body?.errCode === 'FORBIDDEN_ACCESS') status = 403
      }
      throw Object.assign(new Error(message), { status })
    }

    const decoder = new TextDecoder()
    const updateProgress = createRealtimeUpdater()
    let buffer = ''
    let event = 'message'
    let data = []
    let eventSize = 0
    while (true) {
      const chunk = await reader.read()
      renewIdle()
      if (controller.signal.aborted) throw controller.signal.reason
      buffer += chunk.done ? decoder.decode() : decoder.decode(chunk.value, { stream: true })
      let end
      while ((end = buffer.search(/[\r\n]/)) >= 0) {
        if (buffer[end] === '\r' && end === buffer.length - 1 && !chunk.done) break
        const line = buffer.slice(0, end)
        const delimiterLength = buffer[end] === '\r' && buffer[end + 1] === '\n' ? 2 : 1
        buffer = buffer.slice(end + delimiterLength)
        eventSize += line.length
        if (eventSize > 4 * 1024 * 1024) throw new Error('进度事件过大')
        if (!line) {
          if (data.length) {
            let payload
            try {
              payload = JSON.parse(data.join('\n'))
            } catch {
              throw new Error('进度事件 JSON 无效')
            }
            if (!payload || typeof payload !== 'object' || Array.isArray(payload)) {
              throw new Error('进度事件格式无效')
            }
            if (updateProgress(() => onEvent(event, payload))) return payload
          }
          event = 'message'
          data = []
          eventSize = 0
          continue
        }
        if (line.startsWith(':')) continue
        const colon = line.indexOf(':')
        const field = colon < 0 ? line : line.slice(0, colon)
        const value = colon < 0 ? '' : line.slice(colon + 1).replace(/^ /, '')
        if (field === 'event') event = value || 'message'
        else if (field === 'data') data.push(value)
      }
      if (buffer.length + eventSize > 4 * 1024 * 1024) throw new Error('进度事件过大')
      if (chunk.done) throw new Error('进度连接中断,未收到完成结果')
    }
  } catch (error) {
    if (controller.signal.aborted) throw controller.signal.reason
    console.error('[json_event_stream]', config.url, error)
    throw error
  } finally {
    clearTimeout(timer)
    clearTimeout(idleTimer)
    signal?.removeEventListener('abort', abort)
    controller.signal.removeEventListener('abort', cancelReader)
    if (reader) {
      try {
        await reader.cancel()
      } catch (error) {
        if (!controller.signal.aborted) console.error('[json_event_stream] close', error)
      }
      reader.releaseLock()
    }
    controller.abort()
  }
}
