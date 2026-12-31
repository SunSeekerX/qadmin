'use strict'

const { execFile, spawn } = require('child_process')
const fs = require('fs')
const fsp = require('fs/promises')
const net = require('net')
const path = require('path')
const { promisify } = require('util')

const execFileAsync = promisify(execFile)
const RETRYABLE_FS_CODES = new Set(['EBUSY', 'EPERM', 'EACCES', 'ENOTEMPTY'])

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms))

/**
 * 监听终端手动触发按键：
 * - TTY 模式：开启 raw mode，单键 r/R 或 Enter 立即触发 onReload，Ctrl+C 触发 onExit('SIGINT')
 * - 非 TTY 模式（管道/脚本/重定向）：不碰 raw mode，支持行输入 r 或空行触发 onReload，EOF 静默忽略
 */
function attachManualKeys({ onReload, onExit, stdin = process.stdin }) {
  let active = true
  let rawEnabled = false
  let lineBuffer = ''

  const triggerReload = () => {
    if (!active) return
    onReload()
  }

  const triggerExit = (signal) => {
    if (!active) return
    cleanup()
    onExit(signal)
  }

  const onRawData = (chunk) => {
    if (!active) return
    const text = typeof chunk === 'string' ? chunk : chunk.toString('utf8')
    if (text.includes('\u0003')) {
      triggerExit('SIGINT')
      return
    }
    // 忽略 ANSI 转义序列（方向键、功能键等），避免误触发
    if (text.startsWith('\u001b')) return
    // 单次输入块（如 \r\n）最多触发一次重编
    if (text === 'r' || text === 'R' || text === '\r' || text === '\n' || text === '\r\n') {
      triggerReload()
    }
  }

  const onLineData = (chunk) => {
    if (!active) return
    const text = typeof chunk === 'string' ? chunk : chunk.toString('utf8')
    if (text.includes('\u0003')) {
      triggerExit('SIGINT')
      return
    }
    lineBuffer += text
    const lines = lineBuffer.split(/\r?\n/)
    lineBuffer = lines.pop() ?? ''
    for (const line of lines) {
      const trimmed = line.trim().toLowerCase()
      if (trimmed === '' || trimmed === 'r') {
        triggerReload()
      }
    }
  }

  const cleanup = () => {
    if (!active) return
    active = false
    stdin.removeListener('data', onRawData)
    stdin.removeListener('data', onLineData)
    if (rawEnabled && stdin.isTTY && typeof stdin.setRawMode === 'function') {
      try {
        stdin.setRawMode(false)
      } catch (_) {}
      rawEnabled = false
    }
    try {
      stdin.pause()
    } catch (_) {}
  }

  if (stdin.isTTY && typeof stdin.setRawMode === 'function') {
    stdin.setEncoding('utf8')
    stdin.setRawMode(true)
    rawEnabled = true
    stdin.resume()
    stdin.on('data', onRawData)
  } else if (stdin.readable && !stdin.readableEnded) {
    stdin.setEncoding('utf8')
    stdin.resume()
    stdin.on('data', onLineData)
  }

  return cleanup
}

/**
 * 终止子进程树并等待进程退出：
 * - Windows 使用 taskkill /PID <pid> /T /F 防止孙进程残留占端口
 * - 非 Windows 先发指定信号，超时兜底 SIGKILL
 */
function killProcessTree(proc, signal = 'SIGTERM', timeoutMs = 8000) {
  return new Promise((resolve) => {
    if (!proc || !proc.pid || proc.exitCode !== null || proc.signalCode !== null) {
      resolve()
      return
    }

    const pid = proc.pid
    let settled = false
    let timer = null
    let forceTimer = null

    const done = () => {
      if (settled) return
      settled = true
      if (timer) clearTimeout(timer)
      if (forceTimer) clearTimeout(forceTimer)
      proc.removeListener('exit', done)
      proc.removeListener('close', done)
      resolve()
    }

    proc.once('exit', done)
    proc.once('close', done)
    timer = setTimeout(done, timeoutMs)

    if (process.platform === 'win32') {
      const killer = spawn('taskkill', ['/PID', String(pid), '/T', '/F'], {
        stdio: 'ignore',
        shell: false,
        windowsHide: true,
      })
      killer.on('error', () => {
        try {
          proc.kill('SIGKILL')
        } catch (_) {}
      })
      return
    }

    try {
      proc.kill(signal)
    } catch (err) {
      if (err && err.code === 'ESRCH') {
        done()
        return
      }
    }

    forceTimer = setTimeout(() => {
      try {
        proc.kill('SIGKILL')
      } catch (_) {}
    }, Math.min(2000, Math.max(500, timeoutMs - 500)))
  })
}

function probeTcpPort(host, port, connectTimeoutMs = 500) {
  return new Promise((resolve) => {
    let settled = false
    const socket = net.createConnection({ host, port })
    const finish = (ok) => {
      if (settled) return
      settled = true
      socket.removeAllListeners()
      socket.destroy()
      resolve(ok)
    }
    socket.setTimeout(connectTimeoutMs)
    socket.once('connect', () => finish(true))
    socket.once('timeout', () => finish(false))
    socket.once('error', () => finish(false))
  })
}

// 只认本地监听地址的完整端口和 PID，不能把另一个终端的旧服务算作本次启动成功。
async function listenerPids(port) {
  if (process.platform === 'win32') {
    const { stdout } = await execFileAsync('netstat.exe', ['-ano'], {
      windowsHide: true, timeout: 5000, maxBuffer: 8 * 1024 * 1024,
    })
    const pids = []
    for (const line of stdout.split('\n')) {
      const match = /^\s*TCP\s+\S+:(\d+)\s+\S+\s+LISTENING\s+(\d+)\s*$/.exec(line)
      if (match && Number(match[1]) === port) pids.push(Number(match[2]))
    }
    return pids
  }
  try {
    const { stdout } = await execFileAsync('lsof', ['-nP', '-t', `-iTCP:${port}`, '-sTCP:LISTEN'], { timeout: 5000 })
    return stdout.trim().split(/\s+/).map(Number)
  } catch (err) {
    if (err.code === 1 && !err.stderr) return []
    throw err
  }
}

const validPort = (port) => Number.isInteger(port) && port > 0 && port <= 65535

async function checkPortAvailable(port, current) {
  if (!validPort(port)) throw new Error(`无效的开发端口：${port}`)
  const other = (await listenerPids(port)).find((pid) => pid !== current?.pid)
  if (other === undefined) return true
  console.error(`端口 ${port} 已被其他进程占用（PID ${other}），已保留原服务。释放端口后按 r 或 Enter 重试`)
  return false
}

async function waitForServerReady(
  proc,
  { host = '127.0.0.1', port, timeoutMs = 120000, pollIntervalMs = 150, isExiting = () => false } = {},
) {
  if (!proc) return { ok: false, reason: 'missing-proc' }

  if (!validPort(port)) return { ok: false, reason: 'invalid-port' }
  const deadline = Date.now() + timeoutMs

  let exitState =
    proc.exitCode !== null || proc.signalCode !== null
      ? { code: proc.exitCode, signal: proc.signalCode }
      : null
  let spawnErr = null

  const onExit = (code, signal) => {
    exitState = { code, signal }
  }
  const onError = (err) => {
    spawnErr = err
  }
  proc.once('exit', onExit)
  proc.once('error', onError)

  try {
    while (Date.now() < deadline) {
      if (isExiting()) return { ok: false, reason: 'exiting' }
      if (spawnErr) return { ok: false, reason: 'spawn-error', error: spawnErr }
      if (exitState) return { ok: false, reason: 'exited', ...exitState }
      const ready = await probeTcpPort(host, port, 500)
      if (ready) {
        const owners = await listenerPids(port)
        if (isExiting()) return { ok: false, reason: 'exiting' }
        if (exitState) return { ok: false, reason: 'exited', ...exitState }
        if (owners.includes(proc.pid)) return { ok: true }
        if (owners.length) return { ok: false, reason: 'port-in-use' }
      }
      await sleep(pollIntervalMs)
    }

    return { ok: false, reason: 'timeout' }
  } finally {
    proc.removeListener('exit', onExit)
    proc.removeListener('error', onError)
  }
}

async function retryFsOp(fn, attempts = 15, delayMs = 150) {
  let lastErr = null
  for (let i = 0; i < attempts; i += 1) {
    try {
      return await fn()
    } catch (err) {
      lastErr = err
      if (!err || !RETRYABLE_FS_CODES.has(err.code) || i === attempts - 1) {
        throw err
      }
      await sleep(delayMs)
    }
  }
  throw lastErr
}

/**
 * 将新构建好的文件或目录安全替换到目标路径（处理 Windows 进程刚退出时的句柄延迟释放）。
 * 当目标是目录且传入 backupPath 时，先移走旧目录再切入新目录，失败时自动回滚，避免留下空目录。
 */
async function replacePathWithRetry(src, dest, { attempts = 15, delayMs = 150, backupPath } = {}) {
  await fsp.mkdir(path.dirname(dest), { recursive: true })
  const destExists = fs.existsSync(dest)

  if (backupPath && destExists) {
    await retryFsOp(() => fsp.rm(backupPath, { recursive: true, force: true }), attempts, delayMs)
    await retryFsOp(() => fsp.rename(dest, backupPath), attempts, delayMs)
    try {
      await retryFsOp(() => fsp.rename(src, dest), attempts, delayMs)
    } catch (err) {
      if (!fs.existsSync(dest) && fs.existsSync(backupPath)) {
        try {
          await retryFsOp(() => fsp.rename(backupPath, dest), attempts, delayMs)
        } catch (_) {}
      }
      throw err
    }
    await retryFsOp(() => fsp.rm(backupPath, { recursive: true, force: true }), attempts, delayMs).catch(() => {})
    return
  }

  if (destExists) {
    await retryFsOp(() => fsp.rm(dest, { recursive: true, force: true }), attempts, delayMs)
  }
  await retryFsOp(() => fsp.rename(src, dest), attempts, delayMs)
}

/**
 * 以非交互 stdin（ignore）执行单次构建/检查命令，避免子进程与外层单键监听争抢 TTY。
 */
function runCommand(label, execPath, argv, { cwd, env, log, onSpawn } = {}) {
  return new Promise((resolve) => {
    const emit = typeof log === 'function' ? log : (msg) => console.log(msg)
    emit(`${label} start`)
    const startedAt = Date.now()
    const proc = spawn(execPath, argv, {
      cwd,
      env,
      stdio: ['ignore', 'inherit', 'inherit'],
      shell: false,
    })
    if (typeof onSpawn === 'function') onSpawn(proc)
    let settled = false
    const finish = (ok) => {
      if (settled) return
      settled = true
      if (typeof onSpawn === 'function') onSpawn(null)
      resolve(ok)
    }
    proc.on('exit', (code, signal) => {
      const ms = Date.now() - startedAt
      if (signal) {
        emit(`${label} killed signal=${signal} ${ms}ms`)
        finish(false)
        return
      }
      if (code === 0) {
        emit(`${label} ok ${ms}ms`)
        finish(true)
        return
      }
      emit(`${label} fail code=${code} ${ms}ms`)
      finish(false)
    })
    proc.on('error', (err) => {
      console.error(err)
      emit(`${label} spawn error`)
      finish(false)
    })
  })
}

module.exports = {
  attachManualKeys,
  checkPortAvailable,
  killProcessTree,
  probeTcpPort,
  replacePathWithRetry,
  runCommand,
  waitForServerReady,
}
