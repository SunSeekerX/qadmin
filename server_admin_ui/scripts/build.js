import { spawn, execSync } from 'child_process'
import path from 'path'
import fs from 'fs'
import { fileURLToPath } from 'url'

const __filename = fileURLToPath(import.meta.url)
const __dirname = path.dirname(__filename)

// 命令行参数：mode + 是否 serve（dev）
const mode = process.argv[2] || 'development'
const isServe = process.argv[3] === '--serve'

// 在 node 里执行 hash 脚本，避免依赖 shell 的 $() 命令替换（Windows cmd 不支持）
let buildHash = ''
try {
  const getHashScript = path.join(__dirname, 'get_build_hash.js')
  if (fs.existsSync(getHashScript)) buildHash = execSync(`node "${getHashScript}"`, { encoding: 'utf8' }).trim()
} catch (e) {
  console.error(e)
}

const env = { ...process.env, NODE_OPTIONS: '--max-old-space-size=4096', VITE_BUILD_HASH: buildHash }

// serve 起 dev server，否则 build
const args = isServe ? ['--mode', mode, '--host'] : ['build', '--mode', mode]

// 优先走本地 node_modules/vite，没有再退 npx
const localVite = path.join(__dirname, '..', 'node_modules', 'vite', 'bin', 'vite.js')
const useLocalBin = fs.existsSync(localVite)
const npmBin = process.platform === 'win32' ? 'npx.cmd' : 'npx'
const viteCommand = useLocalBin ? process.execPath : npmBin
const viteArgs = useLocalBin ? [localVite, ...args] : ['vite', ...args]
const vite = spawn(viteCommand, viteArgs, { env, stdio: 'inherit' })

vite.on('error', (err) => {
  console.error('Failed to start vite:', err)
  process.exit(1)
})

vite.on('exit', (code) => {
  if (code !== 0 && code !== null) process.exit(code)
})
