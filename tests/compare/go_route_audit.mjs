// 只读源码审计，不启动服务、不登录、不连接或清理共享数据库。
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..')
const files = (dir, suffix) => fs.readdirSync(dir, { withFileTypes: true }).flatMap(e => e.isDirectory() ? files(path.join(dir, e.name), suffix) : e.name.endsWith(suffix) ? [path.join(dir, e.name)] : [])
const normalize = value => ('/' + value.split('/').filter(Boolean).join('/')).replace(/[:*][a-zA-Z_]\w*/g, ':param')
const nest = new Set()
for (const file of files(path.join(root, 'server/src'), 'controller.ts')) {
  const source = fs.readFileSync(file, 'utf8').replace(/\/\*[\s\S]*?\*\//g, '')
  let prefix = ''
  for (const m of source.matchAll(/@Controller\(\s*(?:['"]([^'"]*)['"])?\s*\)|@(Get|Post|Put|Delete|Patch)\(\s*(?:['"]([^'"]*)['"])?\s*\)/g)) {
    if (!m[2]) prefix = m[1] || ''
    else { const endpoint = normalize(prefix + '/' + (m[3] || '')); if (endpoint !== '/') nest.add(m[2].toUpperCase() + ' ' + endpoint) }
  }
}
const go = new Set()
for (const file of files(path.join(root, 'server_go/internal'), '.go')) {
  if (file.endsWith('_test.go') || file.endsWith(path.join('app', 'router.go'))) continue
  const groups = new Map([['api', ''], ['auth', ''], ['public', '']])
  for (const line of fs.readFileSync(file, 'utf8').split('\n')) {
    if (line.trimStart().startsWith('//')) continue
    const group = line.match(/(\w+)\s*:?=\s*(\w+)\.Group\("([^"]*)"/)
    if (group && groups.has(group[2])) groups.set(group[1], groups.get(group[2]) + '/' + group[3])
    const route = line.match(/(\w+)\.(GET|POST|PUT|DELETE|PATCH)\("([^"]*)"/)
    if (!route) continue
    if (!groups.has(route[1])) throw new Error(`无法解析路由组 ${path.relative(root, file)}: ${line.trim()}`)
    go.add(route[2] + ' ' + normalize(groups.get(route[1]) + '/' + route[3]))
  }
}
const missing = [...nest].filter(route => !go.has(route)).sort()
console.log(`Go 路由对齐：Nest ${nest.size} 个契约，Go ${go.size} 个路由，缺失 ${missing.length} 个。`)
for (const route of missing) console.error('缺失:', route)
if (missing.length) process.exitCode = 1
