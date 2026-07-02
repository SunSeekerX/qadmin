// bun 开发链路显式禁用 shell，避免 Windows 把 bunx/bun 包进 cmd 批处理。
// 否则 Ctrl+C 优雅关闭后仍会冒出 batch 的 Y/N 提示，并可能被终端错误解码成乱码。
const { spawn } = require('child_process')
const { existsSync, rmSync } = require('fs')
const path = require('path')

require('dotenv').config({ path: path.join(__dirname, '..', '.env.development'), quiet: true, debug: false })

const ROOT = path.join(__dirname, '..')
const DIST_MAIN = path.join(ROOT, 'dist', 'main.js')

// 删掉旧产物，等 nest 编译出新的再启动 bun
if (existsSync(DIST_MAIN)) {
  rmSync(path.join(ROOT, 'dist'), { recursive: true, force: true })
}

const env = { ...process.env, NODE_ENV: 'development', TZ: 'UTC' }

// nest build --watch
const nest = spawn('bunx', ['nest', 'build', '--watch'], { cwd: ROOT, env, stdio: 'pipe', shell: false })
nest.stdout.on('data', (d) => process.stdout.write(`[nest] ${d}`))
nest.stderr.on('data', (d) => process.stderr.write(`[nest] ${d}`))
nest.on('exit', (code) => {
  console.log(`[nest] exited with code ${code}`)
  process.exit(code || 1)
})

// 等 dist/main.js 出现后启动 bun
const waitForDist = () => {
  if (existsSync(DIST_MAIN)) {
    startBun()
    return
  }
  setTimeout(waitForDist, 500)
}

let bunProc = null

const startBun = () => {
  console.log('[bun_dev] dist/main.js ready, starting bun --watch...')
  bunProc = spawn('bun', ['--watch', 'dist/main.js'], { cwd: ROOT, env, stdio: 'inherit', shell: false })
  bunProc.on('exit', (code) => {
    console.log(`[bun] exited with code ${code}`)
  })
}

const cleanup = () => {
  if (bunProc) bunProc.kill()
  nest.kill()
  process.exit(0)
}

process.on('SIGINT', cleanup)
process.on('SIGTERM', cleanup)

waitForDist()
