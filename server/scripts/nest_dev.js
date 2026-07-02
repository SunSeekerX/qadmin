// 直接用 node 启动本地 @nestjs/cli，绕过 Windows npx/cmd 批处理包装。
// 否则 Ctrl+C 时外层 cmd 会弹 “Terminate batch job (Y/N)?”，终端编码不匹配时显示成乱码。
// 包装层必须显式用 node 而非 process.execPath：bun 作为父进程包装层时，
// Windows 下 Ctrl+C 后应用的关停日志会被按 GBK 乱码（bun 只跑应用本体没问题，见 --exec bun）。
const { spawn } = require('child_process')
const path = require('path')

require('dotenv').config({ path: path.join(__dirname, '..', '.env.development'), quiet: true, debug: false })

const ROOT = path.join(__dirname, '..')
const NEST_BIN = path.join(ROOT, 'node_modules', '@nestjs', 'cli', 'bin', 'nest.js')

const watchArgs = process.argv.slice(2)
// 纯 swc 编译，产物用 bun 执行；swc 不做类型检查(交给 IDE)，swagger 文档字段靠手写 @ApiProperty
const args = [NEST_BIN, 'start', '-b', 'swc', '--exec', 'bun', ...watchArgs]
// 进程恒 UTC（对齐契约「服务器 UTC」+ bun_dev.js）；业务时区只在显示/日界显式处理，不靠进程 TZ
const env = { ...process.env, NODE_ENV: 'development', TZ: 'UTC', FORCE_COLOR: process.env.FORCE_COLOR || '1' }

const child = spawn('node', args, {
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
