'use strict'

// Go 本地手动开发托管器:
// - 不监听文件变动,避免改代码或 AI 写文件时打断正在进行的本地测试
// - 按 r 或 Enter 才触发重新编译并重启; 编译失败保留当前运行中的旧进程继续服务
const { execFile, spawn } = require('child_process')
const fsp = require('fs/promises')
const path = require('path')
const { promisify } = require('util')

const {
  attachManualKeys,
  checkPortAvailable,
  killProcessTree,
  replacePathWithRetry,
  runCommand,
  waitForServerReady,
} = require(path.join(__dirname, '..', '..', 'server_data', 'dev_tools', 'manual_dev_keys.cjs'))

const ROOT = path.join(__dirname, '..')
const TMP_DIR = path.join(ROOT, 'tmp')
const EXT = process.platform === 'win32' ? '.exe' : ''
const RUN_BIN = path.join(TMP_DIR, `server_${process.pid}${EXT}`)
const NEXT_BIN = path.join(TMP_DIR, `server_${process.pid}.new${EXT}`)
const LOG_PREFIX = '[go_dev]'
const execFileAsync = promisify(execFile)

const appArgs = process.argv.slice(2)
const buildEnv = {
  ...process.env,
  CGO_ENABLED: '0',
  GOWORK: 'off',
  GOMAXPROCS: process.env.GOMAXPROCS || '4',
}

let child = null
let activeBuildProc = null
let activeCycle = null
let exiting = false

const log = (msg) => console.log(`${LOG_PREFIX} ${msg}`)

// 用即将启动的二进制解析同一份配置和参数。预检只输出端口和可选的监听主机。
async function readListenAddress() {
  const check = execFileAsync(NEXT_BIN, appArgs, {
    cwd: ROOT,
    env: { ...process.env, MANUAL_DEV_PORT: 'check' },
    windowsHide: true,
    timeout: 15000,
  })
  activeBuildProc = check.child
  try {
    const { stdout } = await check
    const [port, host] = stdout.trim().split(/\r?\n/).at(-1).split(/\s+/)
    return { port: Number(port), host: !host || host === '0.0.0.0' ? '127.0.0.1' : host === '::' ? '::1' : host }
  } finally {
    activeBuildProc = null
  }
}

const cleanupTempFile = async (filePath) => {
  try {
    await fsp.rm(filePath, { force: true })
  } catch (_) {}
}

// 清理前次终端被直接关闭遗留的同前缀二进制(避免 160MB+ 旧产物在 tmp/ 堆积); 仍在运行的进程会被文件锁或 PID 检查跳过
const cleanupStaleBins = async () => {
  let entries = []
  try {
    entries = await fsp.readdir(TMP_DIR)
  } catch (_) {
    return
  }
  const ownPrefix = `server_${process.pid}`
  for (const name of entries) {
    const match = /^server_(\d+)(\.new)?(\.exe)?$/.exec(name)
    if (!match || name.startsWith(ownPrefix)) continue
    const pid = Number(match[1])
    let alive = false
    try {
      process.kill(pid, 0)
      alive = true
    } catch (err) {
      if (err && err.code === 'EPERM') alive = true
    }
    if (!alive) {
      await cleanupTempFile(path.join(TMP_DIR, name))
    }
  }
}

const buildArgs = () => {
  const args = ['build', '-p', process.env.GO_DEV_BUILD_P || '2']
  args.push('-buildvcs=false', '-ldflags=-s -w', '-o', NEXT_BIN, './cmd/server')
  return args
}

const stopChild = async (signal = 'SIGTERM') => {
  const proc = child
  child = null
  if (!proc) return
  await killProcessTree(proc, signal)
}

const startServer = async (port, host) => {
  if (exiting) return { ok: false, reason: 'exiting' }

  const proc = spawn(RUN_BIN, appArgs, {
    cwd: ROOT,
    env: { ...process.env, MANUAL_DEV_PORT: String(port) },
    stdio: ['ignore', 'inherit', 'inherit'],
    shell: false,
  })
  // 同步登记，避免切换窗口内 Ctrl+C 漏杀新拉起的 Go 进程
  child = proc

  proc.on('exit', (code, signal) => {
    if (child !== proc) return
    child = null
    if (exiting) return
    log(`app exited code=${code ?? 'null'} signal=${signal ?? 'null'} · 修复后按 r 或 Enter 重新编译启动`)
  })

  if (exiting) {
    await stopChild('SIGTERM')
    return { ok: false, reason: 'exiting' }
  }

  log(`进程已启动 (PID ${proc.pid ?? 'unknown'})，等待端口 ${port} 就绪...`)
  const readiness = await waitForServerReady(proc, {
    host,
    port,
    timeoutMs: 300000,
    isExiting: () => exiting,
  })
  if (exiting) {
    await stopChild('SIGTERM')
    return { ok: false, reason: 'exiting' }
  }
  return readiness
}

const runManualCycle = async (reason) => {
  if (exiting) return
  if (activeCycle) {
    log('构建进行中，请等待当前编译完成')
    return
  }
  activeCycle = (async () => {
    try {
      log(`trigger=${reason}`)
      await fsp.mkdir(TMP_DIR, { recursive: true })
      await cleanupTempFile(NEXT_BIN)
      if (exiting) return

      const buildOk = await runCommand('go-build', 'go', buildArgs(), {
        cwd: ROOT,
        env: buildEnv,
        log,
        onSpawn: (proc) => {
          activeBuildProc = proc
          if (exiting && proc) {
            void killProcessTree(proc, 'SIGTERM')
          }
        },
      })
      if (exiting) {
        await cleanupTempFile(NEXT_BIN)
        return
      }
      if (!buildOk) {
        await cleanupTempFile(NEXT_BIN)
        if (child) {
          log('编译失败，旧服务继续运行 · 修复后按 r 或 Enter 重试')
        } else {
          log('编译失败 · 修复后按 r 或 Enter 重试')
        }
        return
      }

      // 编译期间配置也可能变更，切换前按新进程实际加载的端口复查。
      const { port, host } = await readListenAddress()
      if (exiting || !(await checkPortAvailable(port, child))) return
      await stopChild('SIGTERM')
      if (exiting) {
        await cleanupTempFile(NEXT_BIN)
        return
      }

      await replacePathWithRetry(NEXT_BIN, RUN_BIN)
      if (exiting) {
        await cleanupTempFile(RUN_BIN)
        return
      }

      const readiness = await startServer(port, host)
      if (exiting) return
      if (readiness.ok) {
        log(`服务已就绪 (port ${port}) · 改代码不自动重启 · 按 r 或 Enter 重新编译，Ctrl+C 退出`)
      } else if (readiness.reason === 'timeout') {
        log(`进程已启动但尚未探测到端口 ${port} 就绪，请检查上方日志`)
      } else {
        log(`服务启动失败 (reason=${readiness.reason} code=${readiness.code ?? 'null'}) · 修复后按 r 或 Enter 重试`)
      }
    } catch (err) {
      if (!exiting) {
        console.error(err)
        log('启动或替换二进制失败 · 按 r 或 Enter 重试')
      }
    }
  })()
  try {
    await activeCycle
  } finally {
    activeCycle = null
  }
}

let cleanupKeys = () => {}

const shutdown = async (signal) => {
  if (exiting) return
  exiting = true
  cleanupKeys()
  log(`shutting down (${signal})...`)
  await Promise.all([killProcessTree(activeBuildProc, signal), stopChild(signal)])
  if (activeCycle) {
    await Promise.race([activeCycle.catch(() => {}), new Promise((r) => setTimeout(r, 3000))])
  }
  // 二次复核，彻底杜绝切换窗口内新拉起子进程残留
  await Promise.all([killProcessTree(activeBuildProc, signal), stopChild(signal)])
  await Promise.all([cleanupTempFile(NEXT_BIN), cleanupTempFile(RUN_BIN)])
  process.exit(0)
}

process.once('SIGINT', () => {
  void shutdown('SIGINT')
})
process.once('SIGTERM', () => {
  void shutdown('SIGTERM')
})

cleanupKeys = attachManualKeys({
  onReload: () => {
    void runManualCycle('manual-key')
  },
  onExit: (sig) => {
    void shutdown(sig)
  },
})

log('manual mode: 不监听文件变更，按 r 或 Enter 触发编译并重启（编译失败保留旧服务）')
void cleanupStaleBins().then(() => runManualCycle('startup'))
