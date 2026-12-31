import { spawn, execFileSync } from 'node:child_process'
import path from 'node:path'
import fs from 'node:fs'
import { fileURLToPath } from 'node:url'

const __filename = fileURLToPath(import.meta.url)
const __dirname = path.dirname(__filename)
const frontendRoot = path.resolve(__dirname, '..')

// 命令行参数：mode + 是否 serve（dev）
const mode = process.argv[2] || 'development'
const isServe = process.argv[3] === '--serve'

// 在 node 里执行 hash 脚本，避免依赖 shell 的 $() 命令替换（Windows cmd 不支持）
let buildHash = ''
try {
  const getHashScript = path.join(__dirname, 'get_build_hash.js')
  if (fs.existsSync(getHashScript)) buildHash = execFileSync(process.execPath, [getHashScript], { cwd: frontendRoot, encoding: 'utf8' }).trim()
} catch (e) {
  console.error(e)
}

const env = { ...process.env, NODE_OPTIONS: '--max-old-space-size=4096', VITE_BUILD_HASH: buildHash }
if (isServe && process.argv.includes('--no-hmr')) env.VITE_DISABLE_HMR = '1'

// serve 起 dev server，否则 build
const args = isServe ? ['--mode', mode, '--host'] : ['build', '--mode', mode]

// 只运行锁文件对应的本地 Vite，不因缺依赖临时下载另一版本。
const localVite = path.join(frontendRoot, 'node_modules', 'vite', 'bin', 'vite.js')
if (!fs.existsSync(localVite)) {
  console.error('[frontend] 缺少本地 Vite，请在 server_admin_ui 执行 pnpm install --frozen-lockfile')
  process.exit(1)
}
const started = performance.now()
console.log(`[frontend] ${isServe ? 'serve' : 'build'} mode=${mode} host=${process.platform} node=${process.version} cwd=${frontendRoot}`)
const vite = spawn(process.execPath, [localVite, ...args], { cwd: frontendRoot, env, stdio: 'inherit' })

vite.on('error', (err) => {
  console.error('Failed to start vite:', err)
  process.exit(1)
})

vite.on('exit', (code) => {
  if (code !== 0) {
    console.error(`[frontend] failed exit=${code}，请检查上方 Vite 错误并修复后重试`)
    process.exit(code ?? 1)
  }
  if (!isServe) console.log(`[frontend] complete seconds=${((performance.now() - started) / 1000).toFixed(1)} output=${path.join(frontendRoot, 'dist')}`)
})
