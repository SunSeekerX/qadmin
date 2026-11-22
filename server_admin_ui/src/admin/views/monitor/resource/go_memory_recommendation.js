const MiB = 1048576
const STEP = 256 * MiB
const SNAPSHOT_TTL_MS = 60000

// 50% 是共享服务器的保守起点,不是 Go 官方固定比例;当前余量及同机进程会进一步收紧.
export const recommendGoMemory = (workers, metrics, now = Date.now()) => {
  const rows = []
  const unavailable = reason => ({ limitMiB: null, reason: reason + '。', rows })
  const goWorkers = workers.filter(worker => worker.lang === 'go')
  if (!goWorkers.length) return unavailable('等待在线 Go 进程上报服务器内存')
  const hostCounts = new Map()
  for (const worker of goWorkers) {
    if (!worker.hostname) return unavailable('缺少服务器标识，暂时无法分摊内存预算')
    hostCounts.set(worker.hostname, (hostCounts.get(worker.hostname) ?? 0) + 1)
  }
  for (const worker of goWorkers) {
    const memory = metrics[worker.id]?.memory
    const name = `${worker.hostname} · PID ${worker.pid}`
    if (!memory || !['systemTotal', 'systemAvailable', 'systemSampledAt', 'rss', 'goManaged'].every(key => Number.isSafeInteger(memory[key]) && memory[key] >= 0) || memory.systemTotal === 0) {
      return unavailable(`${name} 尚未上报完整的服务器内存，请等待新版 Go 进程刷新`)
    }
    if (now - memory.systemSampledAt > SNAPSHOT_TTL_MS || memory.systemSampledAt > now + SNAPSHOT_TTL_MS) {
      return unavailable(`${name} 内存采样已过期，请刷新后再使用推荐值`)
    }
    const peers = hostCounts.get(worker.hostname)
    const reserve = Math.max(STEP, memory.systemTotal * 0.1)
    // 空闲增长额度由同机 Go 进程均分,已有非 Go RSS 不纳入 runtime 的可用预算.
    const room = Math.min(memory.rss, memory.goManaged) + (memory.systemAvailable - reserve) / peers
    const candidate = Math.min(memory.systemTotal * 0.5 / peers, room)
    const limitMiB = Math.max(0, Math.floor(candidate / STEP) * 256)
    rows.push({ id: worker.id, name, peers, total: memory.systemTotal, available: memory.systemAvailable, reserve, managed: memory.goManaged, limitMiB, constrained: memory.systemMemoryLimit > 0 })
  }
  const limitMiB = Math.min(...rows.map(row => row.limitMiB))
  if (limitMiB === 0) return unavailable('当前内存余量不足，暂不提供推荐值')
  if (rows.some(row => row.managed > limitMiB * MiB)) {
    return unavailable('保守预算低于部分进程当前的 Go 管理内存，暂不推荐自动下调；请结合负载评估')
  }
  return { limitMiB, rows, reason: '以有效内存的 50% 为起点，同机 Go 进程均分；同时为系统保留有效内存的 10%（至少 256 MiB）可用余量，向下取整至 256 MiB。' }
}
