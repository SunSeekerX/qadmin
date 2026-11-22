// 表格弹层/按钮收口的合规扫描器（只读，不改文件）
//
// 判据：el-table 行内是否还有 el-button / el-tag / el-tooltip / el-popconfirm。
// 这四类是「纯展示或可委托」的，标准要求换成纯 HTML + 整格事件委托 + 共用单实例，
// 机制与判据见 src/admin/libs/table_popper.js 头注释。
//
// 三处刻意排除（排错了会让排序失真，之前就因此把最重的表漏掉过）：
//   ① type="expand" 列的内容 —— EP 只在该行展开时才建
//      (table-body/render-helper.mjs:102 `if (parent.props.preserveExpandedContent || expanded)`，
//       全项目无人设该 prop)。注意：它只是「懒」不是「不用改」，展开后照样是每行成本，
//       故本扫描器【不】排除它，只在 census 模式下按需排除。
//   ② <template #header> 槽 —— 每列渲染一次、不随行数增长，真的不用改。
//   ③ 已显式 :persistent="false" 的 popover/dropdown 的槽内容 —— 懒建。
//
// 不报的：el-icon(1 个 computed、无 watch 无 inject，很便宜)、
//         el-switch/el-input/el-select/el-input-number(交互控件，必须是组件)。
//
// 用法：
//   node scripts/scan_table_popper_compliance.js [srcDir]
//   node scripts/scan_table_popper_compliance.js src --min=5   # 只看每行 >=5 的表
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const args = process.argv.slice(2)
const frontendRoot = fileURLToPath(new URL('../', import.meta.url))
const ROOT = path.resolve(frontendRoot, args.find((a) => !a.startsWith('--')) || 'src/admin')
const MIN = Number((args.find((a) => a.startsWith('--min=')) || '--min=1').slice(6))

const files = []
const walk = (dir) => {
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name)
    if (entry.isDirectory()) {
      if (!/node_modules|dist|\.git/.test(entry.name)) walk(full)
    } else if (entry.name.endsWith('.vue')) files.push(full)
  }
}
walk(ROOT)

// 删掉一段区间内、指定标签的成对块（用栈配平，支持嵌套）
const dropBlock = (src, openRe, tagName) => {
  let out = src
  for (;;) {
    openRe.lastIndex = 0
    const open = openRe.exec(out)
    if (!open) return out
    let depth = 1
    const close = new RegExp('<(\\/?)' + tagName + '(?![-\\w])((?:"[^"]*"|\'[^\']*\'|[^>"\'])*?)(\\/?)>', 'g')
    close.lastIndex = open.index + open[0].length
    let m
    let end = out.length
    while ((m = close.exec(out))) {
      if (m[3]) continue
      if (!m[1]) depth++
      else {
        depth--
        if (depth === 0) { end = m.index + m[0].length; break }
      }
    }
    out = out.slice(0, open.index) + out.slice(end)
  }
}

// 删掉已显式 :persistent="false" 的 popover/dropdown 整块（含它的槽内容）——
// 头注释里的排除项 ③。这些弹层内容是「打开时才建」，不随行数增长，与 #header 同理不在标准范围。
//
// 之前只写了注释没写实现（注释声明排除、代码没排除），方向上是偏严：会把惰性槽里的
// el-tag/el-button 当成违规、逼人去改一个本就懒建的位置。补上让二者一致。
// 只认显式写了 :persistent="false" 的：不写就是默认 true（popover/dropdown 与 tooltip/popconfirm 相反），
// 那才是真要报的重点。
const dropLazyPoppers = (src) => {
  let out = src
  for (const tag of ['el-popover', 'el-dropdown']) {
    for (;;) {
      // 开标签里带 :persistent="false"（属性顺序不限，故先匹配整个开标签再看内容）
      const openRe = new RegExp('<' + tag + '(?![-\\w])((?:"[^"]*"|\'[^\']*\'|[^>"\'])*?)>', 'g')
      let found = null
      let m
      while ((m = openRe.exec(out))) {
        if (/:persistent\s*=\s*"false"/.test(m[1])) { found = m; break }
      }
      if (!found) break
      // 自闭合的没有槽内容，直接删开标签本身即可
      if (/\/$/.test(found[1].trim())) {
        out = out.slice(0, found.index) + out.slice(found.index + found[0].length)
        continue
      }
      const close = new RegExp('<(\\/?)' + tag + '(?![-\\w])((?:"[^"]*"|\'[^\']*\'|[^>"\'])*?)(\\/?)>', 'g')
      close.lastIndex = found.index + found[0].length
      let depth = 1
      let end = out.length
      let c
      while ((c = close.exec(out))) {
        if (c[3]) continue
        if (!c[1]) depth++
        else if (--depth === 0) { end = c.index + c[0].length; break }
      }
      out = out.slice(0, found.index) + out.slice(end)
    }
  }
  return out
}

const TARGET = ['el-button', 'el-tag', 'el-tooltip', 'el-popconfirm']
const rows = []
let total = 0

for (const file of files) {
  const src = fs.readFileSync(file, 'utf8')
  const templateStart = src.indexOf('<template>')
  const scriptStart = src.indexOf('<script')
  if (templateStart < 0) continue
  const tpl = src
    .slice(templateStart, scriptStart > templateStart ? scriptStart : src.length)
    .replace(/<!--[\s\S]*?-->/g, '')

  // 顶层 el-table 区间（栈配平，嵌套表算在外层区间内）
  const tableRe = /<(\/?)el-table(?![-\w])((?:"[^"]*"|'[^']*'|[^>"'])*?)(\/?)>/g
  let m
  let depth = 0
  let start = -1
  const regions = []
  while ((m = tableRe.exec(tpl))) {
    if (m[3]) continue
    if (!m[1]) { if (depth === 0) start = m.index; depth++ }
    else { depth--; if (depth === 0 && start >= 0) { regions.push([start, m.index]); start = -1 } }
  }

  for (const [a, b] of regions) {
    const line = tpl.slice(0, a).split('\n').length
    // #header 槽每列只渲染一次，不随行数增长 → 不在标准范围
    // 已显式 :persistent="false" 的 popover/dropdown 槽内容是打开时才建 → 同理排除（见 dropLazyPoppers）
    const body = dropLazyPoppers(dropBlock(tpl.slice(a, b), /<template\s+#header\s*>/g, 'template'))
    const counts = {}
    let sum = 0
    for (const comp of TARGET) {
      const n = (body.match(new RegExp('<' + comp + '(?![-\\w])', 'g')) || []).length
      if (n) { counts[comp] = n; sum += n }
    }
    if (sum >= MIN) {
      total += sum
      rows.push({ file, line, sum, detail: Object.entries(counts).map(([k, v]) => `${k.replace('el-', '')}=${v}`).join(' ') })
    }
  }
}

rows.sort((x, y) => y.sum - x.sum)
for (const r of rows) console.log(`${String(r.sum).padStart(3)}  ${r.file}:${r.line}  ${r.detail}`)
console.log(`\n未合规表数: ${rows.length}   行内待转实例总数: ${total}`)
