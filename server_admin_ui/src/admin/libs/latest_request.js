// 最新请求序号守卫 + AbortController 取消封装（防止连续筛选/切换部门时旧响应覆盖当前视图或提前结束 loading）
export const createLatestRequestRunner = () => {
  let generation = 0
  let activeController = null

  const cancel = () => {
    generation++
    if (activeController) {
      activeController.abort()
      activeController = null
    }
  }

  const run = async (task, { onStart, onSuccess, onError, onFinish } = {}) => {
    if (activeController) {
      activeController.abort()
    }
    const controller = typeof AbortController !== 'undefined' ? new AbortController() : null
    activeController = controller
    const current = ++generation
    const isLatest = () => current === generation

    onStart?.()
    try {
      const result = await task(controller?.signal)
      if (!isLatest()) return { stale: true, ok: false }
      if (!result) {
        onError?.(null)
        return { stale: false, ok: false }
      }
      await onSuccess?.(result, isLatest)
      return { stale: false, ok: true, result }
    } catch (error) {
      if (!isLatest()) return { stale: true, ok: false }
      onError?.(error)
      return { stale: false, ok: false, error }
    } finally {
      if (activeController === controller) {
        activeController = null
      }
      if (isLatest()) {
        onFinish?.()
      }
    }
  }

  return {
    run,
    cancel,
    getGeneration: () => generation,
  }
}
