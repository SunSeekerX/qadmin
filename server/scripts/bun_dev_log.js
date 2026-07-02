// bun dev log 包装器同样禁止 shell 包装，原因和 dev_log.js 一样。
// 这样 Ctrl+C 时只保留应用自己的优雅关闭日志，不混入 Windows batch 提示乱码。
// 输出按级别拆进 logs_dev/（与 node 版共用同一目录，一次只跑一个）。
const { spawn } = require('child_process')
const path = require('path')

const { startLevelLogging } = require('./dev_log_split')

const ROOT = path.join(__dirname, '..')
const logger = startLevelLogging(path.join(ROOT, 'logs_dev'))

const child = spawn('bun', ['run', 'scripts/bun_dev.js'], {
  cwd: ROOT,
  stdio: ['inherit', 'pipe', 'pipe'],
  env: { ...process.env, FORCE_COLOR: '1' },
})

logger.pipe(child.stdout, process.stdout, 'info')
logger.pipe(child.stderr, process.stderr, 'error')

const cleanup = (code) => {
  logger.end(() => process.exit(code ?? 1))
}

child.on('close', cleanup)

for (const sig of ['SIGINT', 'SIGTERM']) {
  process.on(sig, () => child.kill(sig))
}
