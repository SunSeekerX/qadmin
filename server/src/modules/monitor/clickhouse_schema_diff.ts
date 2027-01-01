// ClickHouse DDL 词法解析与 Schema Diff 规范化纯函数（与 mysql_schema_diff.ts 同构，无 DI 依赖）

export interface ParsedColumn {
  name: string
  type: string
  defaultKind: string
  defaultExpression: string
}

export interface ParsedTable {
  columns: ParsedColumn[]
  engineFull: string
  partitionKey: string
  sortingKey: string
  ttl: string
}

export interface ParsedMaterializedView {
  name: string
  toTable: string
  selectBody: string
}

export const splitSqlStatements = (sql: string): string[] => {
  const statements: string[] = []
  let current = ''
  let inSingleQuote = false
  let inDoubleQuote = false
  let inBacktick = false
  let inLineComment = false
  let inBlockComment = false

  for (let i = 0; i < sql.length; i++) {
    const ch = sql[i]
    const next = sql[i + 1]

    if (inLineComment) {
      if (ch === '\n') inLineComment = false
      continue
    }
    if (inBlockComment) {
      if (ch === '*' && next === '/') { i++; inBlockComment = false }
      continue
    }
    if (inSingleQuote) {
      current += ch
      if (ch === '\\') { current += next || ''; i++ }
      else if (ch === "'" && next === "'") { current += "'"; i++ }
      else if (ch === "'") inSingleQuote = false
      continue
    }
    if (inDoubleQuote) {
      current += ch
      if (ch === '"') inDoubleQuote = false
      continue
    }
    if (inBacktick) {
      current += ch
      if (ch === '`') inBacktick = false
      continue
    }

    if (ch === '-' && next === '-') { inLineComment = true; i++; continue }
    if (ch === '/' && next === '*') { inBlockComment = true; i++; continue }
    if (ch === "'") { inSingleQuote = true; current += ch; continue }
    if (ch === '"') { inDoubleQuote = true; current += ch; continue }
    if (ch === '`') { inBacktick = true; current += ch; continue }

    if (ch === ';') {
      const trimmed = current.trim()
      if (trimmed) statements.push(trimmed)
      current = ''
      continue
    }

    current += ch
  }

  const trimmed = current.trim()
  if (trimmed) statements.push(trimmed)

  return statements
}

export const extractTargetDatabase = (sql: string): string | null => {
  const createTable = sql.match(/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\./i)
  if (createTable) return createTable[1]

  const alterTable = sql.match(/ALTER\s+TABLE\s+(\w+)\./i)
  if (alterTable) return alterTable[1]

  const createMv = sql.match(/CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\./i)
  if (createMv) return createMv[1]

  return null
}

const stripLineComments = (sql: string): string => {
  let result = ''
  let inQuote = false
  let i = 0
  while (i < sql.length) {
    const ch = sql[i]
    if (inQuote) {
      result += ch
      if (ch === "'" && sql[i + 1] === "'") { result += "'"; i += 2; continue }
      if (ch === "'") inQuote = false
      i++
      continue
    }
    if (ch === "'") { inQuote = true; result += ch; i++; continue }
    if (ch === '-' && sql[i + 1] === '-') {
      const nl = sql.indexOf('\n', i)
      i = nl === -1 ? sql.length : nl
      continue
    }
    result += ch
    i++
  }
  return result
}

const parseColumnDef = (line: string): ParsedColumn | null => {
  const trimmed = line.trim()
  if (!trimmed) return null

  const nameMatch = trimmed.match(/^`?(\w+)`?\s+/)
  if (!nameMatch) return null
  const name = nameMatch[1]
  let pos = nameMatch[0].length

  let type = ''
  let depth = 0
  while (pos < trimmed.length) {
    const ch = trimmed[pos]
    if (ch === '(') depth++
    if (ch === ')') depth--
    if (ch === ' ' && depth === 0) break
    type += ch
    pos++
  }

  if (!type) return null

  let defaultKind = ''
  let defaultExpression = ''
  const rest = trimmed.slice(pos).trim()
  const defMatch = rest.match(/^(DEFAULT|MATERIALIZED|ALIAS)\s+/i)
  if (defMatch) {
    defaultKind = defMatch[1].toUpperCase()
    let expr = rest.slice(defMatch[0].length)
    expr = expr.replace(/\s+AFTER\s+\S+\s*$/i, '')
    expr = expr.replace(/\s+COMMENT\s+'(?:[^'\\]|\\.)*'\s*$/i, '')
    defaultExpression = expr.trim()
  }

  return { name, type, defaultKind, defaultExpression }
}

const parseCreateTableColumns = (sql: string): ParsedColumn[] => {
  const bodyStart = sql.indexOf('(')
  if (bodyStart === -1) return []

  let depth = 1
  let i = bodyStart + 1
  while (i < sql.length && depth > 0) {
    const ch = sql[i]
    if (ch === "'") { i++; while (i < sql.length && sql[i] !== "'") i++; i++; continue }
    if (ch === '(') depth++
    if (ch === ')') depth--
    i++
  }
  const rawBody = sql.slice(bodyStart + 1, i - 1)
  const body = stripLineComments(rawBody)

  const parts: string[] = []
  let current = ''
  depth = 0
  for (const ch of body) {
    if (ch === '(') depth++
    if (ch === ')') depth--
    if (ch === ',' && depth === 0) { parts.push(current.trim()); current = '' }
    else current += ch
  }
  if (current.trim()) parts.push(current.trim())

  return parts.map(parseColumnDef).filter((c): c is ParsedColumn => c !== null)
}

const extractEngineFullFromDdl = (sql: string): string => {
  const match = sql.match(/\)\s*ENGINE\s*=\s*(\w+(?:\([^)]*\))?)/i)
  return match ? match[1] : ''
}

const extractClauseBetween = (sql: string, startKeyword: string, stopKeywords: string[]): string => {
  const enginePos = sql.search(/\)\s*ENGINE\b/i)
  if (enginePos === -1) return ''
  const afterEngine = sql.slice(enginePos)

  const startPattern = new RegExp(`\\b${startKeyword}\\s+`, 'i')
  const startMatch = afterEngine.match(startPattern)
  if (!startMatch) return ''

  const start = startMatch.index! + startMatch[0].length
  let end = afterEngine.length

  for (const stop of stopKeywords) {
    const stopPattern = new RegExp(`\\b${stop}\\b`, 'i')
    const stopMatch = afterEngine.slice(start).match(stopPattern)
    if (stopMatch && start + stopMatch.index! < end) {
      end = start + stopMatch.index!
    }
  }

  return afterEngine.slice(start, end).trim()
}

export const parseDdlForDatabase = (content: string, targetDb: string): Map<string, ParsedTable> => {
  const statements = splitSqlStatements(content)

  const allDefs = new Map<string, ParsedTable>()
  const clones = new Map<string, string>()

  for (const stmt of statements) {
    if (/^\s*CREATE\s+DATABASE\b/i.test(stmt)) continue
    if (/^\s*CREATE\s+MATERIALIZED\s+VIEW\b/i.test(stmt)) continue

    const cloneMatch = stmt.match(/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+AS\s+(\w+)\.(\w+)/i)
    if (cloneMatch) {
      clones.set(`${cloneMatch[1]}.${cloneMatch[2]}`, `${cloneMatch[3]}.${cloneMatch[4]}`)
      continue
    }

    const createMatch = stmt.match(/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s*\(/i)
    if (createMatch) {
      const fullKey = `${createMatch[1]}.${createMatch[2]}`
      const columns = parseCreateTableColumns(stmt)
      const engineFull = extractEngineFullFromDdl(stmt)
      const partitionKey = extractClauseBetween(stmt, 'PARTITION BY', ['ORDER BY', 'PRIMARY KEY', 'TTL', 'SETTINGS'])
      const sortingKey = extractClauseBetween(stmt, 'ORDER BY', ['TTL', 'SETTINGS', 'SAMPLE BY'])
      const ttl = extractClauseBetween(stmt, 'TTL', ['SETTINGS'])
      allDefs.set(fullKey, { columns, engineFull, partitionKey, sortingKey, ttl })
      continue
    }

    const alterMatch = stmt.match(/ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?/i)
    if (alterMatch) {
      const fullKey = `${alterMatch[1]}.${alterMatch[2]}`
      const rest = stmt.slice(alterMatch.index! + alterMatch[0].length)
      const col = parseColumnDef(rest)
      if (col) {
        const existing = allDefs.get(fullKey)
        if (existing && !existing.columns.some(c => c.name === col.name)) {
          existing.columns.push(col)
        }
      }
    }
  }

  const result = new Map<string, ParsedTable>()

  for (const [fullKey, def] of allDefs) {
    const [db, table] = fullKey.split('.')
    if (db === targetDb) result.set(table, def)
  }

  for (const [fullKey, sourceKey] of clones) {
    const [db, table] = fullKey.split('.')
    if (db !== targetDb) continue
    const source = allDefs.get(sourceKey)
    if (source) {
      result.set(table, {
        columns: [...source.columns],
        engineFull: source.engineFull,
        partitionKey: source.partitionKey,
        sortingKey: source.sortingKey,
        ttl: source.ttl,
      })
    }
  }

  for (const stmt of statements) {
    const alterMatch = stmt.match(/ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?/i)
    if (!alterMatch) continue
    const [, db, table] = alterMatch
    if (db !== targetDb) continue
    const existing = result.get(table)
    if (!existing) continue
    const rest = stmt.slice(alterMatch.index! + alterMatch[0].length)
    const col = parseColumnDef(rest)
    if (col && !existing.columns.some(c => c.name === col.name)) {
      existing.columns.push(col)
    }
  }

  return result
}

export const normalizeKey = (key: string): string => {
  let s = key.trim()
  if (s.startsWith('(') && s.endsWith(')')) s = s.slice(1, -1)
  return s.replace(/\s+/g, ' ').trim()
}

const DECIMAL_PRECISION: Record<number, number> = { 32: 9, 64: 18, 128: 38, 256: 76 }
export const normalizeType = (type: string): string => {
  const m = type.match(/^Decimal(\d+)\((\d+)\)$/)
  if (m) {
    const precision = DECIMAL_PRECISION[Number(m[1])]
    if (precision) return `Decimal(${precision}, ${m[2]})`
  }
  const nm = type.match(/^(Nullable|LowCardinality|Array)\((.+)\)$/)
  if (nm) return `${nm[1]}(${normalizeType(nm[2])})`
  return type
}

export const normalizeDefault = (def: string): string => def.replace(/\s+/g, ' ').trim().toLowerCase()

export const extractEnginePart = (engineFull: string): string => {
  const match = engineFull.match(/^(\w+(?:\([^)]*\))?)/)
  return match ? match[1] : engineFull
}

export const normalizeEngine = (engine: string): string => engine.replace(/\s+/g, '').replace(/\(\)$/, '')

export const normalizeTtl = (ttl: string): string => {
  let s = ttl.replace(/\s+/g, ' ').trim().toLowerCase()
  s = s.replace(/interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year)/g,
    (_, n, unit) => `tointerval${unit}(${n})`)
  s = s.replace(/\s+delete\s*$/, '')
  return s
}

export const extractTtlFromCreateQuery = (sql: string): string => {
  const match = sql.match(/\bTTL\s+(.+?)(?:\s+SETTINGS\b|\s*$)/i)
  return match ? match[1].trim() : ''
}

export const extractMvToTable = (sql: string): string => {
  const match = sql.match(/\bTO\s+(?:\w+\.)?(\w+)/i)
  return match ? match[1] : ''
}

export const extractMvSelect = (sql: string): string => {
  const match = sql.match(/\bAS\s+(SELECT\b.+)/is)
  return match ? match[1] : ''
}

export const normalizeMvSelect = (select: string): string =>
  select
    .replace(/`/g, '')
    .replace(/\b\w+\./g, '')
    .replace(/\s+/g, ' ')
    .replace(/\s*,\s*/g, ', ')
    .replace(/\(\s+/g, '(')
    .replace(/\s+\)/g, ')')
    .trim()
    .toLowerCase()

export const parseDdlMaterializedViews = (content: string, targetDb: string): ParsedMaterializedView[] => {
  const statements = splitSqlStatements(content)
  const result: ParsedMaterializedView[] = []
  for (const stmt of statements) {
    const match = stmt.match(/CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+TO\s+(?:\w+\.)?(\w+)\s+AS\s+(SELECT\b.+)/is)
    if (!match) continue
    if (match[1] !== targetDb) continue
    result.push({ name: match[2], toTable: match[3], selectBody: match[4] })
  }
  return result
}
