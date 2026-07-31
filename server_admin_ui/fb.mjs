// 修复脚本: 删除「开标签内部」的空行
// 成因: size_migrate 首版判换行只认 \n, CRLF 文件里 cutEnd 处是 \r, 换行没被吃掉 → 留孤立 \r 成空行
// 开标签内部的空行永不具语义(属性之间), 所以按标签范围删是安全的; 只删纯空白行(可含 \r), 不动其它
// 用法: node fix_blank_in_tag.mjs <根目录> [--dry]

import { readFileSync, writeFileSync, readdirSync, statSync } from 'node:fs'
import { join } from 'node:path'

const ROOT = process.argv[2]
const DRY = process.argv.includes('--dry')
if (!ROOT) { console.error('用法: node fix_blank_in_tag.mjs <根目录> [--dry]'); process.exit(2) }

const walk = (dir, out = []) => {
  for (const name of readdirSync(dir)) {
    const path = join(dir, name)
    if (statSync(path).isDirectory()) walk(path, out)
    else if (name.endsWith('.vue')) out.push(path)
  }
  return out
}

const blockRanges = (src) => {
  const ranges = []
  for (const tag of ['script', 'style']) {
    const re = new RegExp(`<${tag}\\b[^>]*>[\\s\\S]*?</${tag}>`, 'g')
    for (let m; (m = re.exec(src));) ranges.push([m.index, m.index + m[0].length])
  }
  return ranges
}

const openTags = (src) => {
  const blocks = blockRanges(src)
  const out = []
  for (let i = 0; i < src.length; i++) {
    if (src[i] !== '<' || !/[A-Za-z]/.test(src[i + 1] ?? '')) continue
    if (blocks.some(([a, b]) => i >= a && i < b)) continue
    let quote = ''
    let j = i + 1
    for (; j < src.length; j++) {
      const ch = src[j]
      if (quote) { if (ch === quote) quote = '' } else if (ch === '"' || ch === "'") quote = ch
      else if (ch === '>') break
    }
    out.push({ start: i, end: j + 1 })
  }
  return out
}

let files = 0
let removed = 0
const samples = []

for (const path of walk(ROOT)) {
  const src = readFileSync(path, 'utf8')
  const edits = []
  for (const { start, end } of openTags(src)) {
    const tag = src.slice(start, end)
    // 逐行找纯空白行(不含首行, 首行必有 <tagname)
    const lines = tag.split('\n')
    if (lines.length < 2) continue
    const kept = lines.filter((line, i) => {
      if (i === 0) return true
      const bare = line.replace(/\r$/, '')
      if (bare.trim() !== '') return true
      removed++
      if (samples.length < 6) samples.push(`${path}: ${JSON.stringify(tag.slice(0, 70))}`)
      return false
    })
    if (kept.length !== lines.length) edits.push({ start, end, next: kept.join('\n') })
  }
  if (!edits.length) continue
  let out = src
  for (let i = edits.length - 1; i >= 0; i--) out = out.slice(0, edits[i].start) + edits[i].next + out.slice(edits[i].end)
  files++
  if (!DRY) writeFileSync(path, out)
}

console.log(`${DRY ? '[dry] ' : ''}files=${files} 删空行=${removed}`)
for (const s of samples) console.log('  ' + s)
