const { spawn } = require('node:child_process')
const { existsSync } = require('node:fs')
const fs = require('node:fs/promises')
const path = require('node:path')

const ROOT = path.join(__dirname, '..')
require('dotenv').config({ path: path.join(ROOT, '.env.development'), quiet: true, debug: false })

const NEST_BIN = path.join(ROOT, 'node_modules', '@nestjs', 'cli', 'bin', 'nest.js')
const TSC_BIN = path.join(ROOT, 'node_modules', 'typescript', 'bin', 'tsc')
const PORT = Number(process.env.SERVER_PORT)
const env = { ...process.env, NODE_ENV: 'development', TZ: 'UTC', FORCE_COLOR: process.env.FORCE_COLOR || '1' }
const options = process.argv.slice(2)

if (options.includes('--watch') || options.includes('-w')) {
  // 保留原自动监听入口及执行器。
  const args = [NEST_BIN, 'start', '-b', 'swc', '--exec', 'bun', ...options]
  const child = spawn(process.execPath, args, {
    cwd: ROOT,
    env,
    stdio: 'inherit',
  })

  let exiting = false

  const shutdown = (signal) => {
    if (exiting) return
    exiting = true
    if (!child.killed) child.kill(signal)
  }

  child.on('exit', (code, signal) => {
    if (signal) {
      process.kill(process.pid, signal)
      return
    }
    process.exit(code ?? 0)
  })

  process.once('SIGINT', () => shutdown('SIGINT'))
  process.once('SIGTERM', () => shutdown('SIGTERM'))
} else {
  // Dockerfile.dev 仅挂载 server 并启动 --watch，手动托管器只在宿主上加载。
  const { attachManualKeys, checkPortAvailable, killProcessTree, replacePathWithRetry, runCommand, waitForServerReady } =
    require('../../server_data/dev_tools/manual_dev_keys.cjs')
  // 保持 main.js 与项目根目录的相对层级，public 和 web 仍从原位置读取。
  const prefix = `.dist_manual_${process.pid}`
  const configDir = path.join(ROOT, prefix)
  const nextDir = path.join(ROOT, `${prefix}_next`)
  const activeDir = path.join(ROOT, `${prefix}_active`)
  const backupDir = path.join(ROOT, `${prefix}_prev`)
  const log = (message) => console.log(`[nest_dev] ${message}`)
  let child = null
  let build = null
  let cycle = null
  let exiting = false

  const fingerprint = async () => {
    const files = (await fs.readdir(path.join(ROOT, 'src'), { recursive: true }))
      .filter(name => /\.(?:ts|js|mjs|json)$/.test(name))
      .map(name => path.join('src', name))
    files.push('nest-cli.json', 'tsconfig.json', 'tsconfig.build.json')
    if (existsSync(path.join(ROOT, '.swcrc'))) files.push('.swcrc')
    const entries = []
    for (const file of files.sort()) {
      const stat = await fs.stat(path.join(ROOT, file))
      entries.push([file, stat.mtimeMs, stat.size])
    }
    return JSON.stringify(entries)
  }

  const command = (label, args) => runCommand(label, process.execPath, args, {
    cwd: ROOT,
    env,
    log,
    onSpawn: (proc) => { build = proc },
  })

  const buildAndStart = async () => {
    if (!(await checkPortAvailable(PORT, child)) || exiting) return
    await fs.mkdir(configDir, { recursive: true })
    await fs.writeFile(path.join(configDir, 'tsconfig.json'), JSON.stringify({
      extends: '../tsconfig.build.json',
      compilerOptions: { outDir: `../${prefix}_next`, tsBuildInfoFile: './build.tsbuildinfo' },
    }))
    const source = await fingerprint()
    if (exiting) return
    const steps = [
      ['typecheck', [TSC_BIN, '-p', 'tsconfig.build.json', '--noEmit', '--tsBuildInfoFile', path.join(configDir, 'typecheck.tsbuildinfo')]],
      ['swc-build', [NEST_BIN, 'build', '-b', 'swc', '--path', `${prefix}/tsconfig.json`]],
    ]
    for (const [label, args] of steps) {
      if (!(await command(label, args))) {
        if (!exiting) log(`${label} 失败${child ? '，旧服务继续运行' : ''} · 修复后按 r 或 Enter 重试`)
        return
      }
      if (exiting) return
      if ((await fingerprint()) !== source) {
        log(`${label} 期间源码发生变更，取消切换${child ? '，旧服务继续运行' : ''} · 请再按 r 或 Enter`)
        return
      }
      if (exiting) return
    }
    await fs.access(path.join(nextDir, 'main.js'))
    if (!(await checkPortAvailable(PORT, child)) || exiting) return
    const previous = child
    child = null
    await killProcessTree(previous)
    if (exiting) return
    await replacePathWithRetry(nextDir, activeDir, { backupPath: backupDir })
    if (exiting) return

    const main = path.join(activeDir, 'main.js')
    const args = options.includes('--debug') ? ['--inspect', main] : [main]
    const proc = spawn(process.execPath, args, { cwd: ROOT, env, stdio: ['ignore', 'inherit', 'inherit'] })
    child = proc
    proc.once('exit', (code, signal) => {
      if (child !== proc) return
      child = null
      if (!exiting) log(`服务已退出 (${signal ?? code}) · 按 r 或 Enter 重试`)
    })
    const ready = await waitForServerReady(proc, { port: PORT, isExiting: () => exiting })
    if (exiting) return
    if (ready.ok) log(`服务已就绪 (port ${PORT}) · 按 r 或 Enter 重新编译，Ctrl+C 退出`)
    else if (ready.reason !== 'exited') log(`未确认服务就绪 (${ready.reason}) · 按 r 或 Enter 重试`)
  }

  const reload = () => {
    if (exiting) return
    if (cycle) return log('构建进行中，请等待当前编译完成')
    cycle = buildAndStart().catch((error) => {
      if (!exiting) {
        console.error(error)
        log('启动或构建失败 · 按 r 或 Enter 重试')
      }
    }).finally(() => { cycle = null })
  }

  const shutdown = async (signal) => {
    if (exiting) return
    exiting = true
    cleanupKeys()
    await Promise.all([killProcessTree(build, signal), killProcessTree(child, signal), cycle])
    await Promise.all([configDir, nextDir, activeDir, backupDir].map(
      dir => fs.rm(dir, { recursive: true, force: true, maxRetries: 5 }),
    ))
    process.exit(0)
  }
  const cleanupKeys = attachManualKeys({ onReload: reload, onExit: shutdown })
  process.once('SIGINT', shutdown)
  process.once('SIGTERM', shutdown)
  log('手动模式 · 按 r 或 Enter 重新编译，Ctrl+C 退出')
  reload()
}
