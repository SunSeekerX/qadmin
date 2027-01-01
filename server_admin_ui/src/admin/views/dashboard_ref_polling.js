import { onActivated, onDeactivated, onMounted, onUnmounted, watch } from 'vue'

// 参考后端 5 秒定时读取 composable（主线 Go/Nest/Rust 只使用 SSE，不启用本定时读取）
export const useDashboardRefPolling = ({ enabled, sources, fetchData, onSnapshot }) => {
  let timer
  let active = true
  let controller

  const load = async () => {
    if (controller) return
    const current = new AbortController()
    controller = current
    try {
      const res = await fetchData({ signal: current.signal })
      if (res && !current.signal.aborted) onSnapshot(res.data, 'snapshot')
    } finally {
      if (controller === current) controller = undefined
    }
  }

  const stop = () => {
    clearInterval(timer)
    timer = undefined
    controller?.abort()
    controller = undefined
  }

  const start = () => {
    if (!enabled() || !active || document.hidden || timer) return
    void load()
    timer = setInterval(() => void load(), 5000)
  }

  const onVisibilityChange = () => {
    if (document.hidden) stop()
    else start()
  }

  watch(sources, () => {
    stop()
    start()
  })

  onMounted(() => {
    document.addEventListener('visibilitychange', onVisibilityChange)
    start()
  })
  onActivated(() => {
    active = true
    start()
  })
  onDeactivated(() => {
    active = false
    stop()
  })
  onUnmounted(() => {
    active = false
    stop()
    document.removeEventListener('visibilitychange', onVisibilityChange)
  })
}
