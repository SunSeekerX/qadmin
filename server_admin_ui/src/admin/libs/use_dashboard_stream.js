import { computed, onActivated, onBeforeUnmount, onDeactivated, onMounted, ref, watch } from 'vue'

import { readJsonEventStreamApi } from '@/admin/libs/json_event_stream.js'

export const useDashboardStream = (apply, { token, source, enabled = () => true, url = '/monitor/dashboard/stream', reset = () => {} }) => {
  const state = ref('connecting'), status = ref(0)
  const label = computed(() => state.value === 'live' ? '实时更新' : state.value === 'partial' ? '部分指标暂不可用' : state.value === 'reconnecting' ? '重新连接中' : state.value === 'error' ? status.value === 401 ? '登录已失效' : '无权查看实时数据' : '正在连接')
  let active = true, disposed = false, controller, reconnectTimer
  let failures = {}
  const start = async () => {
    if (disposed || !active || document.hidden || !enabled() || !token() || controller) return
    const current = new AbortController()
    controller = current
    try {
      await readJsonEventStreamApi({ url, method: 'GET', background: true, silent: true, reportError: false }, {
        signal: current.signal, idleTimeoutMs: 45_000,
        onEvent: (event, data) => {
          if (current.signal.aborted || controller !== current || disposed || !active) return
          if (event !== 'snapshot' && event !== 'patch') return
          if (event === 'snapshot') failures = {}
          if ('errors' in data) failures = data.errors
          apply(data, event)
          state.value = Object.keys(failures).length ? 'partial' : 'live'
        },
      })
    } catch (error) {
      if (current.signal.aborted || controller !== current || disposed) return
      status.value = error.status ?? 0
      if (error.status === 401 || error.status === 403) { state.value = 'error'; return }
      state.value = 'reconnecting'
      reconnectTimer = setTimeout(start, 3000)
    } finally {
      if (controller === current) controller = undefined
    }
  }
  const stop = () => {
    clearTimeout(reconnectTimer)
    controller?.abort()
    controller = undefined
  }
  const visibilityChanged = () => { if (document.hidden) stop(); else void start() }
  watch([token, source, enabled], () => { stop(); failures = {}; status.value = 0; state.value = 'connecting'; reset(); void start() })
  onMounted(() => { document.addEventListener('visibilitychange', visibilityChanged); void start() })
  onActivated(() => { active = true; void start() })
  onDeactivated(() => { active = false; stop() })
  onBeforeUnmount(() => { disposed = true; stop(); document.removeEventListener('visibilitychange', visibilityChanged) })
  return { state, label }
}
