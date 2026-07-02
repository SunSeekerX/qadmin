// dev:log 分级落盘共享逻辑：把子进程输出按级别拆进 <logsDir>/{debug,info,warn,error}.log
const fs = require('fs')
const path = require('path')
const { StringDecoder } = require('string_decoder')

// 完整 ANSI 转义序列 + 末尾可能的不完整序列
const ANSI_RE = /\x1B(?:\[[?>=!]*[0-9;]*[ -/]*[A-Za-z~]|\].*?(?:\x07|\x1B\\)|\[[?>=!]*[0-9;]*)/g
const stripAnsi = (str) => str.replace(ANSI_RE, '')

// CustomLogger 沿用 Nest ConsoleLogger 格式：[Nest] PID - 时间  LEVEL [Context] msg
// warn/error/fatal 走 stderr、log/debug/verbose 走 stdout，故按流给默认级别，再用行内 token 细分
const LEVEL_RE = / (ERROR|WARN|DEBUG|VERBOSE|LOG|FATAL) \[/
const TOKEN_TO_FILE = { LOG: 'info', VERBOSE: 'debug', DEBUG: 'debug', WARN: 'warn', ERROR: 'error', FATAL: 'error' }

const startLevelLogging = (logsDir) => {
  fs.mkdirSync(logsDir, { recursive: true })
  const stamp = new Date().toISOString()
  const streams = {}
  for (const level of ['debug', 'info', 'warn', 'error']) {
    streams[level] = fs.createWriteStream(path.join(logsDir, `${level}.log`), { flags: 'w' })
    streams[level].write(`[dev_log] session_start ${stamp}\n`)
  }

  // 匹配到级别 token 就切换当前文件，匹配不到(续行/堆栈)沿用上一条的级别
  const routeLine = (line, ctx) => {
    const m = LEVEL_RE.exec(line)
    if (m) ctx.current = TOKEN_TO_FILE[m[1]]
    streams[ctx.current].write(line + '\n')
  }

  // raw chunk 原样回显到真实终端(保留颜色)，去 ANSI 后按行拆进分级文件
  const sources = []
  const pipe = (source, target, defaultLevel) => {
    const decoder = new StringDecoder('utf8')
    const ctx = { buf: '', current: defaultLevel }
    sources.push({ source, decoder, ctx })
    source.on('data', (chunk) => {
      target.write(chunk)
      ctx.buf += stripAnsi(decoder.write(chunk))
      let idx
      while ((idx = ctx.buf.indexOf('\n')) !== -1) {
        routeLine(ctx.buf.slice(0, idx), ctx)
        ctx.buf = ctx.buf.slice(idx + 1)
      }
    })
    source.on('end', () => {
      const rem = stripAnsi(decoder.end())
      if (rem) ctx.buf += rem
      if (ctx.buf) routeLine(ctx.buf, ctx)
      ctx.buf = ''
    })
  }

  const end = (cb) => {
    // 兜底强退时源流可能没走到 end：先摘监听防 write-after-end，再把已读到的残行落盘
    for (const { source, decoder, ctx } of sources) {
      source.removeAllListeners('data')
      source.removeAllListeners('end')
      const rem = stripAnsi(decoder.end())
      if (rem) ctx.buf += rem
      if (ctx.buf) {
        routeLine(ctx.buf, ctx)
        ctx.buf = ''
      }
    }
    const all = Object.values(streams)
    let left = all.length
    for (const s of all) s.end(() => { if (--left === 0) cb() })
  }

  return { pipe, end }
}

module.exports = { startLevelLogging }
