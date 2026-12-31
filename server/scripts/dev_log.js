// 直接拉起 nest_dev.js，不经 npx/shell:true 包装，避免 Windows 下 Ctrl+C 时 cmd 提示混入日志。
// 输出按级别拆进 ../server_data/shared/logs/nest/（三套后端共用日志目录；dev:log 才落盘，默认 dev 不落盘）。
const { spawn } = require('child_process')
const path = require('path')

const { startLevelLogging } = require('./dev_log_split')

const logsDir = path.join(__dirname, '..', '..', 'server_data', 'shared', 'logs', 'nest')
const logger = startLevelLogging(logsDir)

const child = spawn(process.execPath, [path.join(__dirname, 'nest_dev.js'), ...process.argv.slice(2)], {
  cwd: path.join(__dirname, '..'),
  stdio: ['inherit', 'pipe', 'pipe'],
  env: { ...process.env, FORCE_COLOR: '1' },
})

// warn/error/fatal 走 stderr、log/debug/verbose 走 stdout（Nest ConsoleLogger 行为），故按流给默认级别
logger.pipe(child.stdout, process.stdout, 'info')
logger.pipe(child.stderr, process.stderr, 'error')

let cleaned = false
const cleanup = (code) => {
  if (cleaned) return
  cleaned = true
  logger.end(() => process.exit(code ?? 1))
}

child.on('close', cleanup)
// 孤儿孙进程会握住继承的 stdio 管道导致 close 永不触发，exit 后兜底退出，留 1s 排空尾部输出
child.on('exit', (code) => setTimeout(() => cleanup(code), 1000))

// 转发信号给子进程，让它自己退出触发 close
for (const sig of ['SIGINT', 'SIGTERM']) {
  process.on(sig, () => child.kill(sig))
}
