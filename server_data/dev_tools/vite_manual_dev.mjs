import { execFileSync, spawn } from 'node:child_process'
import fs from 'node:fs'
import fsp from 'node:fs/promises'
import { createRequire } from 'node:module'
import path from 'node:path'
import manualKeys from './manual_dev_keys.cjs'

const { attachManualKeys, checkPortAvailable, killProcessTree, replacePathWithRetry, runCommand, waitForServerReady } = manualKeys

const ROOT = process.cwd()
// 同一项目不同终端（包括独立验证端口）只读写自己的快照。
const SESSION_DIR = `.tmp/dist_manual_${process.pid}`
const ACTIVE_DIR_REL = `${SESSION_DIR}/active`
const NEXT_DIR_REL = `${SESSION_DIR}/next`
const ACTIVE_DIR = path.join(ROOT, ACTIVE_DIR_REL)
const NEXT_DIR = path.join(ROOT, NEXT_DIR_REL)
const PREV_DIR = path.join(ROOT, SESSION_DIR, 'prev')
const LOCAL_VITE = path.join(ROOT, 'node_modules', 'vite', 'bin', 'vite.js')
const LOG_PREFIX = '[vite_dev]'

const log = (msg) => console.log(`${LOG_PREFIX} ${msg}`)

function parseArgs(argv) {
  const opts = {
    mode: 'development',
    port: '',
    host: null,
    basePath: '/',
    buildHashScript: '',
    maxOldSpaceSize: '',
    serveNoHmr: false,
  }
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i]
    if (arg === '--mode' && argv[i + 1]) {
      opts.mode = argv[++i]
    } else if (arg === '--port' && argv[i + 1]) {
      opts.port = argv[++i]
    } else if (arg === '--base-path' && argv[i + 1]) {
      opts.basePath = argv[++i]
    } else if (arg === '--host') {
      const next = argv[i + 1]
      if (next && !next.startsWith('--')) {
        opts.host = next
        i += 1
      } else {
        opts.host = true
      }
    } else if (arg === '--build-hash-script' && argv[i + 1]) {
      opts.buildHashScript = argv[++i]
    } else if (arg === '--max-old-space-size' && argv[i + 1]) {
      opts.maxOldSpaceSize = argv[++i]
    } else if (arg === '--serve-nohmr') {
      opts.serveNoHmr = true
    }
  }
  return opts
}

function buildRuntimeEnv(opts, extra = {}) {
  // Vite 依据 NODE_ENV === 'production' 决定 import.meta.env.DEV/PROD;
  // development 模式下必须显式设为 development，避免静态快照落成 isDev=false / isProd=true
  const nodeEnv = opts.mode === 'production' ? 'production' : 'development'
  const env = { ...process.env, NODE_ENV: nodeEnv, ...extra }
  if (opts.maxOldSpaceSize && !(env.NODE_OPTIONS || '').includes('--max-old-space-size')) {
    env.NODE_OPTIONS = `${env.NODE_OPTIONS ? `${env.NODE_OPTIONS} ` : ''}--max-old-space-size=${opts.maxOldSpaceSize}`
  }
  return env
}

function computeBuildHash(opts) {
  if (!opts.buildHashScript) return ''
  const scriptPath = path.resolve(ROOT, opts.buildHashScript)
  if (!fs.existsSync(scriptPath)) return ''
  try {
    return execFileSync(process.execPath, [scriptPath], { cwd: ROOT, encoding: 'utf8' }).trim()
  } catch (err) {
    log(`warning: compute build hash failed: ${err.message}`)
    return ''
  }
}

const opts = parseArgs(process.argv.slice(2))
if (!fs.existsSync(LOCAL_VITE)) throw new Error('找不到项目本地 Vite，请先在当前前端目录执行 pnpm install')

// 轻量备用模式: vite dev 但关闭 HMR (不自动刷页/不弹红屏，改完浏览器手动 F5)
if (opts.serveNoHmr) {
  const viteArgs = ['--mode', opts.mode]
  if (opts.port) viteArgs.push('--port', opts.port)
  if (opts.host === true) viteArgs.push('--host')
  else if (typeof opts.host === 'string') viteArgs.push('--host', opts.host)
  const proc = spawn(process.execPath, [LOCAL_VITE, ...viteArgs], {
    cwd: ROOT,
    env: buildRuntimeEnv(opts, { VITE_DISABLE_HMR: '1' }),
    stdio: 'inherit',
    shell: false,
  })
  proc.on('error', (err) => {
    console.error('Failed to start vite:', err)
    process.exit(1)
  })
  proc.on('exit', (code, signal) => {
    process.exit(signal ? 1 : (code ?? 0))
  })
} else {
  const port = Number(opts.port)
  const loadEnv = opts.host === null ? createRequire(path.join(ROOT, 'package.json'))('vite').loadEnv : null
  let previewProc = null
  let activeBuildProc = null
  let activeCycle = null
  let cycleInFlight = false
  let exiting = false
  let cleanupKeys = () => {}

  const cleanupDir = async (dirPath) => {
    try {
      await fsp.rm(dirPath, { recursive: true, force: true })
    } catch (_) {}
  }

  const stopPreview = async (signal = 'SIGTERM') => {
    const proc = previewProc
    previewProc = null
    if (!proc) return
    await killProcessTree(proc, signal)
  }

  const startPreview = async (probeHost) => {
    if (exiting) return { ok: false, reason: 'exiting' }

    // Vite 的项目锁不区分输出目录、端口。手动模式独占自己的目录，监听仍严格限定指定端口。
    const viteArgs = ['preview', '--mode', opts.mode, '--outDir', ACTIVE_DIR_REL, '--strictPort', '--port', opts.port, '--bypass-lock']
    if (opts.host === true) viteArgs.push('--host')
    else if (typeof opts.host === 'string') viteArgs.push('--host', opts.host)

    const proc = spawn(process.execPath, [LOCAL_VITE, ...viteArgs], {
      cwd: ROOT,
      env: buildRuntimeEnv(opts),
      stdio: ['ignore', 'inherit', 'inherit'],
      shell: false,
    })
    // 同步登记，避免 spawn 期间触发 Ctrl+C 漏杀新进程
    previewProc = proc

    proc.on('exit', (code, signal) => {
      if (previewProc !== proc) return
      previewProc = null
      if (exiting) return
      log(`preview exited code=${code ?? 'null'} signal=${signal ?? 'null'} · 按 r 或 Enter 重新构建启动`)
    })

    if (exiting) {
      await stopPreview('SIGTERM')
      return { ok: false, reason: 'exiting' }
    }

    const readiness = await waitForServerReady(proc, {
      host: probeHost,
      port,
      timeoutMs: 30000,
      isExiting: () => exiting,
    })
    if (exiting) {
      await stopPreview('SIGTERM')
      return { ok: false, reason: 'exiting' }
    }
    return readiness
  }

  const runManualCycle = async (reason) => {
    if (exiting) return
    if (cycleInFlight) {
      log('构建进行中，请等待当前编译完成')
      return
    }
    cycleInFlight = true
    const cycleTask = (async () => {
      try {
        log(`trigger=${reason}`)
        if (!(await checkPortAvailable(port, previewProc))) return
        if (exiting) return
        await cleanupDir(NEXT_DIR)
        if (exiting) return

        const buildHash = computeBuildHash(opts)
        const buildEnv = buildRuntimeEnv(opts, { MANUAL_DEV_SNAPSHOT: '1' })
        if (buildHash) buildEnv.VITE_BUILD_HASH = buildHash
        const argv = [
          LOCAL_VITE,
          'build',
          '--mode',
          opts.mode,
          '--outDir',
          NEXT_DIR_REL,
          '--emptyOutDir',
          '--bypass-lock',
        ]

        const buildOk = await runCommand('vite-build', process.execPath, argv, {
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
          await cleanupDir(NEXT_DIR)
          return
        }
        if (!buildOk) {
          await cleanupDir(NEXT_DIR)
          if (previewProc) {
            log('构建失败，当前页面快照继续运行 · 修复后按 r 或 Enter 重试')
          } else {
            log('首次构建失败 · 修复后按 r 或 Enter 重试')
          }
          return
        }

        if (!(await checkPortAvailable(port, previewProc))) return
        await stopPreview('SIGTERM')
        if (exiting) {
          await cleanupDir(NEXT_DIR)
          return
        }

        await replacePathWithRetry(NEXT_DIR, ACTIVE_DIR, { backupPath: PREV_DIR })
        if (exiting) return

        const host = opts.host ?? loadEnv(opts.mode, ROOT).VITE_DEV_HOST
        const probeHost = host === '::' ? '::1' : typeof host === 'string' && host !== '0.0.0.0' ? host : '127.0.0.1'
        const readiness = await startPreview(probeHost)
        if (exiting) return
        const displayHost = probeHost.includes(':') ? `[${probeHost}]` : probeHost
        const urlHint = `http://${displayHost}:${port}${opts.basePath}`
        if (readiness.ok) {
          log(`快照已就绪 (${urlHint}, outDir=${ACTIVE_DIR_REL}) · 改源码/外部 build 不影响当前快照 · 按 r 或 Enter 重新构建（完成后浏览器 F5 刷新），Ctrl+C 退出`)
        } else if (readiness.reason === 'timeout') {
          log(`preview 已启动但尚未探测到端口就绪 (${urlHint})，请检查上方日志`)
        } else {
          log(`preview 启动失败 (reason=${readiness.reason} code=${readiness.code ?? 'null'}) · 修复后按 r 或 Enter 重试`)
        }
      } catch (err) {
        if (!exiting) {
          console.error(err)
          log('构建或切换静态快照失败 · 按 r 或 Enter 重试')
        }
      } finally {
        cycleInFlight = false
        if (activeCycle === cycleTask) activeCycle = null
      }
    })()
    activeCycle = cycleTask
    await cycleTask
  }

  const shutdown = async (signal) => {
    if (exiting) return
    exiting = true
    cleanupKeys()
    log(`shutting down (${signal})...`)
    await Promise.all([killProcessTree(activeBuildProc, signal), stopPreview(signal)])
    if (activeCycle) {
      await Promise.race([activeCycle.catch(() => {}), new Promise((r) => setTimeout(r, 3000))])
    }
    // 二次复核，彻底杜绝切换窗口内新拉起子进程残留
    await Promise.all([killProcessTree(activeBuildProc, signal), stopPreview(signal)])
    await fsp.rm(path.join(ROOT, SESSION_DIR), { recursive: true, force: true, maxRetries: 5 })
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

  log(`manual snapshot mode (mode=${opts.mode}, NODE_ENV=${opts.mode === 'production' ? 'production' : 'development'}, outDir=${ACTIVE_DIR_REL}): 改源码不自动热更新，按 r 或 Enter 重新构建快照（失败保留旧页面）`)
  void runManualCycle('startup')
}
