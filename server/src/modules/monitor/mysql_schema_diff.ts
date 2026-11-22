import { createHash } from 'crypto'
import { readFile } from 'fs/promises'
import { resolve } from 'path'

interface BaselineColumn { name: string; type: string; nullable: boolean; default: string | null; comment: string; extra: string; collation: string; definition: string }
interface BaselineIndex { name: string; signature: string; definition: string; type: string; comment: string; visible: boolean }
interface BaselineTable { name: string; createSql: string; engine: string; collation: string; comment: string; rowFormat: string; columns: BaselineColumn[]; indexes: BaselineIndex[] }
interface Baseline { version: number; sha256: string; tables: BaselineTable[] }
type Row = Record<string, any>

export async function loadMysqlBaseline(): Promise<Baseline> {
  const dir = resolve(process.cwd(), '..', 'server_data/shared/mysql')
  const [source, projection] = await Promise.all([readFile(resolve(dir, 'init.sql')), readFile(resolve(dir, 'schema_baseline.json'), 'utf8')])
  const baseline: Baseline = JSON.parse(projection)
  if (baseline.version !== 1 || baseline.sha256 !== createHash('sha256').update(source.toString('utf8').replace(/\r\n/g, '\n')).digest('hex')) {
    throw new Error('init.sql 基线投影过期，请在 server_go 运行 go run ./cmd/schema_baseline')
  }
  return baseline
}

const quote = (name: string) => '`' + name.replace(/`/g, '``') + '`'
const normalizeType = (value: string) => value.replace(/'(?:\\.|''|[^'])*'|[^']+/g, part => part.startsWith("'") ? part : part.toLowerCase()).replace(/\b(tinyint|smallint|mediumint|int|bigint)\(\d+\)/g, '$1').replace(/\binteger\b/g, 'int').replace(/\b(datetime|timestamp|time)\(0\)/g, '$1').trim()
const normalizeDefault = (value: string | null) => value == null ? '<NULL>' : /^current_timestamp(?:\(\))?$/i.test(value) ? 'CURRENT_TIMESTAMP' : String(value)
const normalizeExtra = (value: string) => value.replace(/DEFAULT_GENERATED/g, '').trim().toLowerCase().replace(/current_timestamp\(\)/g, 'current_timestamp')

// 与 Go/Rust 使用相同的生成投影和 information_schema 口径，只产出建议，不执行。
export function diffMysqlSchema(database: string, baseline: Baseline, tables: Row[], columns: Row[], indexes: Row[]) {
  const statements: Array<{ index: number; sql: string; category: 'safe' | 'dangerous' }> = []
  const add = (sql: string, category: 'safe' | 'dangerous') => statements.push({ index: statements.length, sql, category })
  const actualTables = new Map(tables.map(t => [t.tableName, t]))
  const columnsByTable = new Map<string, Map<string, Row>>()
  const indexesByTable = new Map<string, Map<string, Row[]>>()
  for (const c of columns) {
    if (!columnsByTable.has(c.tableName)) columnsByTable.set(c.tableName, new Map())
    columnsByTable.get(c.tableName)!.set(c.columnName, c)
  }
  for (const i of indexes) {
    if (!indexesByTable.has(i.tableName)) indexesByTable.set(i.tableName, new Map())
    const group = indexesByTable.get(i.tableName)!
    if (!group.has(i.indexName)) group.set(i.indexName, [])
    group.get(i.indexName)!.push(i)
  }
  const expectedNames = new Set(baseline.tables.map(t => t.name))
  for (const table of baseline.tables) {
    const actual = actualTables.get(table.name)
    if (!actual) { add(table.createSql, 'safe'); continue }
    const prefix = `ALTER TABLE ${quote(table.name)} `
    const actualCols = columnsByTable.get(table.name) || new Map<string, Row>()
    const actualIndexes = indexesByTable.get(table.name) || new Map<string, Row[]>()
    const columnNames = new Set(table.columns.map(c => c.name))
    for (const col of table.columns) {
      const a = actualCols.get(col.name)
      if (!a) { add(prefix + 'ADD COLUMN ' + col.definition, 'safe'); continue }
      if (col.type !== normalizeType(a.columnType) || col.nullable !== (a.isNullable === 'YES') || normalizeDefault(col.default) !== normalizeDefault(a.columnDefault) || col.comment !== a.columnComment || normalizeExtra(col.extra) !== normalizeExtra(a.extra) || (a.collationName && col.collation && col.collation !== a.collationName)) {
        add(prefix + 'MODIFY COLUMN ' + col.definition, 'dangerous')
      }
    }
    for (const name of [...actualCols.keys()].filter(n => !columnNames.has(n)).sort()) add(prefix + 'DROP COLUMN ' + quote(name), 'dangerous')
    const indexNames = new Set(table.indexes.map(i => i.name))
    const dropIndex = (name: string) => name === 'PRIMARY' ? 'DROP PRIMARY KEY' : 'DROP INDEX ' + quote(name)
    for (const index of table.indexes) {
      const parts = actualIndexes.get(index.name) || []
      const kind = index.name === 'PRIMARY' ? 'PRIMARY' : Number(parts[0]?.nonUnique) === 0 ? 'UNIQUE' : 'INDEX'
      const signature = parts.length ? kind + '(' + parts.map(p => quote(p.columnName) + (p.subPart == null ? '' : `(${p.subPart})`) + (p.collation === 'D' ? ' DESC' : '')).join(',') + ')' : ''
      const attrsDiffer = parts.length && (index.type.toUpperCase() !== parts[0].indexType.toUpperCase() || index.comment !== (parts[0].indexComment || '') || index.visible !== (parts[0].isVisible !== 'NO'))
      if (signature !== index.signature || attrsDiffer) {
        if (parts.length) add(prefix + dropIndex(index.name), 'dangerous')
        add(prefix + 'ADD ' + index.definition, 'safe')
      }
    }
    for (const name of [...actualIndexes.keys()].filter(n => !indexNames.has(n)).sort()) add(prefix + dropIndex(name), 'dangerous')
    if (table.engine && table.engine.toLowerCase() !== actual.engine.toLowerCase()) add(prefix + 'ENGINE=' + table.engine, 'dangerous')
    if (table.collation && table.collation !== actual.tableCollation) add(prefix + 'COLLATE=' + table.collation, 'dangerous')
    if (table.comment !== actual.tableComment) add(prefix + "COMMENT='" + table.comment.replace(/\\/g, '\\\\').replace(/'/g, "''") + "'", 'dangerous')
    if (table.rowFormat && table.rowFormat.toLowerCase() !== actual.rowFormat.toLowerCase()) add(prefix + 'ROW_FORMAT=' + table.rowFormat, 'dangerous')
  }
  for (const name of [...actualTables.keys()].filter(n => !expectedNames.has(n)).sort()) add('DROP TABLE ' + quote(name), 'dangerous')
  return { database, baseline: 'init.sql', total: statements.length, dangerousCount: statements.filter(s => s.category === 'dangerous').length, statements }
}
