export const applyWorkerMetrics = (current, incoming) => {
  const existing = new Map(current.workers.map(worker => [worker.id, worker]))
  const workers = incoming.workers.map(worker => {
    const previous = existing.get(worker.id)
    if (!previous) return worker
    for (const key of Object.keys(previous)) if (!Object.hasOwn(worker, key)) delete previous[key]
    for (const [key, value] of Object.entries(worker)) if (JSON.stringify(previous[key]) !== JSON.stringify(value)) previous[key] = value
    return previous
  })
  if (workers.length !== current.workers.length || workers.some((worker, index) => worker !== current.workers[index])) current.workers = workers
  for (const key of Object.keys(current.metrics)) if (!Object.hasOwn(incoming.metrics, key)) delete current.metrics[key]
  for (const [key, value] of Object.entries(incoming.metrics)) if (JSON.stringify(current.metrics[key]) !== JSON.stringify(value)) current.metrics[key] = value
  for (const [key, value] of Object.entries(incoming)) if (key !== 'workers' && key !== 'metrics' && JSON.stringify(current[key]) !== JSON.stringify(value)) current[key] = value
}

