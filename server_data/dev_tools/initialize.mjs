import { spawn } from 'node:child_process'
import { randomUUID } from 'node:crypto'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..')
export const initializationTasks = mode => {
  if (!['setup', 'reset'].includes(mode)) throw new Error('仅支持 setup / reset')
  return [['mysqlc'], ['chc', ...(mode === 'reset' ? ['reset'] : [])], ...(mode === 'reset' ? [['redisc']] : [])]
}
export async function initialize(mode, execute = spawn) {
  const tasks = initializationTasks(mode)
  const owned = new Set()
  let cancelled = false
  const run = args => new Promise((resolve, reject) => {
    const child = execute('docker', args, { cwd: root, stdio: 'inherit', windowsHide: true })
    child.once('error', reject)
    child.once('close', code => code === 0 ? resolve() : reject(new Error(`Docker 退出码 ${code}`)))
  })
  const stop = () => {
    cancelled = true
    for (const name of owned) void run(['stop', name]).catch(error => console.error(error.message))
  }
  process.once('SIGINT', stop)
  process.once('SIGTERM', stop)
  try {
    await run(['compose', '-f', 'server_data/dev_tools/dev_env.compose.yml', 'up', '-d', 'mysql', 'redis', 'clickhouse'])
    if (cancelled) throw new Error('初始化已取消')
    const results = await Promise.allSettled(tasks.map(async task => {
      const name = `qadmin_initialize_${task[0]}_${randomUUID().replaceAll('-', '')}`
      await run(['compose', '-f', 'server_data/dev_tools/dev_tools.compose.yml', 'run', '-d', '--name', name, '--no-deps', ...task])
      owned.add(name)
      if (cancelled) await run(['stop', name])
      // docker wait 的进程退出码不等于容器退出码，必须读取真实结果。
      const child = execute('docker', ['wait', name], { cwd: root, stdio: ['ignore', 'pipe', 'inherit'], windowsHide: true })
      const done = new Promise((resolve, reject) => {
        let output = ''
        child.stdout.on('data', chunk => { output += chunk })
        child.once('error', reject)
        child.once('close', code => code === 0 && /^0\s*$/.test(output) ? resolve() : reject(new Error(`${task[0]} 失败：${output.trim() || code}`)))
      })
      const result = await done.then(() => null, error => error)
      await run(['logs', name])
      await run(['rm', name])
      owned.delete(name)
      if (result) throw result
    }))
    const failure = results.find(result => result.status === 'rejected')
    if (failure) throw failure.reason
    if (cancelled) throw new Error('初始化已取消')
  } finally {
    process.removeListener('SIGINT', stop)
    process.removeListener('SIGTERM', stop)
  }
}
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  initialize(process.argv[2]).catch(error => { console.error(error.message); process.exitCode = 1 })
}
