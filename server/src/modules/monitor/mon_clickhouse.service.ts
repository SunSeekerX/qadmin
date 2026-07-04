import { readFileSync } from 'fs'
import { join, resolve } from 'path'
import { Injectable, Logger } from '@nestjs/common'

import { ApiException } from 'src/common/types'
import { env } from 'src/common/env'
import { ClickHouseService } from 'src/shared/clickhouse.service'
import { ReqChTableDataDto } from './monitor.dto'

const LIMIT = 500

@Injectable()
export class MonClickHouseService {
  private readonly logger = new Logger(MonClickHouseService.name)

  constructor(private readonly clickhouse: ClickHouseService) {}

  // ========== 验证 ==========

  private async validateTableName(tableName: string): Promise<string> {
    const rows = await this.clickhouse.query<{ name: string }>(
      `SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}`,
      { name: tableName },
    )
    if (rows.length === 0) throw new ApiException('表不存在')
    return rows[0].name
  }

  private async validateColumnName(tableName: string, columnName: string): Promise<string> {
    const rows = await this.clickhouse.query<{ name: string }>(
      `SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}`,
      { t: tableName, n: columnName },
    )
    if (rows.length === 0) throw new ApiException('列不存在')
    return rows[0].name
  }

  // ========== 表概览 ==========

  async getTables() {
    const [tables, parts] = await Promise.all([
      this.clickhouse.query<{
        tableName: string
        engine: string
        totalRows: string
        totalBytes: string
        partitionKey: string
        sortingKey: string
        primaryKey: string
        metadataModificationTime: string
      }>(`
        SELECT
          name AS tableName,
          engine,
          total_rows AS totalRows,
          total_bytes AS totalBytes,
          partition_key AS partitionKey,
          sorting_key AS sortingKey,
          primary_key AS primaryKey,
          metadata_modification_time AS metadataModificationTime
        FROM system.tables
        WHERE database = currentDatabase()
          AND engine NOT IN ('MaterializedView', 'View')
        ORDER BY name
      `),
      this.clickhouse.query<{
        tableName: string
        partitionCount: string
        activeRows: string
        diskBytes: string
        minDate: string
        maxDate: string
      }>(`
        SELECT
          table AS tableName,
          count() AS partitionCount,
          sum(rows) AS activeRows,
          sum(bytes_on_disk) AS diskBytes,
          min(min_date) AS minDate,
          max(max_date) AS maxDate
        FROM system.parts
        WHERE database = currentDatabase() AND active = 1
        GROUP BY table
        ORDER BY table
      `),
    ])

    const partsMap = new Map(parts.map(p => [p.tableName, p]))

    return tables.map(t => {
      const p = partsMap.get(t.tableName)
      return {
        tableName: t.tableName,
        engine: t.engine,
        totalRows: Number(t.totalRows),
        totalBytes: Number(t.totalBytes),
        partitionKey: t.partitionKey,
        sortingKey: t.sortingKey,
        primaryKey: t.primaryKey,
        metadataModificationTime: t.metadataModificationTime,
        partitionCount: p ? Number(p.partitionCount) : 0,
        activeRows: p ? Number(p.activeRows) : 0,
        diskBytes: p ? Number(p.diskBytes) : 0,
        minDate: p?.minDate ?? '',
        maxDate: p?.maxDate ?? '',
      }
    })
  }

  // ========== Dashboard 概览 ==========

  async getOverview() {
    try {
      const [meta, parts] = await Promise.all([
        this.clickhouse.query<{ version: string; uptime: string; db: string }>(
          `SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db`,
        ),
        this.clickhouse.query<{ tableName: string; rows: string; bytes: string }>(`
          SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes
          FROM system.parts
          WHERE database = currentDatabase() AND active = 1
          GROUP BY table
          ORDER BY bytes DESC
        `),
      ])
      const totalRows = parts.reduce((sum, p) => sum + Number(p.rows), 0)
      const totalBytes = parts.reduce((sum, p) => sum + Number(p.bytes), 0)
      const uptimeSeconds = Number(meta[0]?.uptime) || 0
      const days = Math.floor(uptimeSeconds / 86400)
      const hours = Math.floor((uptimeSeconds % 86400) / 3600)
      const minutes = Math.floor((uptimeSeconds % 3600) / 60)
      return {
        connected: true,
        version: meta[0]?.version ?? '',
        database: meta[0]?.db ?? '',
        uptime: `${days}天${hours}小时${minutes}分钟`,
        tableCount: parts.length,
        totalRows,
        totalBytes,
        topTables: parts.slice(0, 5).map(p => ({ tableName: p.tableName, rows: Number(p.rows), bytes: Number(p.bytes) })),
      }
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      return { connected: false, version: '', database: '', uptime: '', tableCount: 0, totalRows: 0, totalBytes: 0, topTables: [] }
    }
  }

  // ========== 列信息 ==========

  async getColumns(tableName: string) {
    const safe = await this.validateTableName(tableName)
    return this.clickhouse.query(`
      SELECT
        name AS columnName,
        type AS columnType,
        default_kind AS defaultKind,
        default_expression AS defaultExpression,
        comment,
        is_in_sorting_key AS isInSortingKey,
        is_in_primary_key AS isInPrimaryKey,
        is_in_partition_key AS isInPartitionKey
      FROM system.columns
      WHERE database = currentDatabase() AND table = {t:String}
      ORDER BY position
    `, { t: safe })
  }

  // ========== 数据浏览 ==========

  async getTableData(tableName: string, dto: ReqChTableDataDto) {
    const safe = await this.validateTableName(tableName)

    const [tableInfo] = await this.clickhouse.query<{ sortingKey: string }>(
      `SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}`,
      { t: safe },
    )

    let whereClause = ''
    const params: Record<string, any> = {}
    if (dto.filterColumn && dto.filterValue) {
      const safeCol = await this.validateColumnName(safe, dto.filterColumn)
      if (dto.filterMode === 'exact') {
        whereClause = `WHERE \`${safeCol}\` = {filterVal:String}`
        params.filterVal = dto.filterValue
      } else {
        whereClause = `WHERE toString(\`${safeCol}\`) LIKE {filterVal:String}`
        params.filterVal = `%${dto.filterValue}%`
      }
    }

    let orderClause = ''
    if (dto.orderByColumn) {
      const safeOrderCol = await this.validateColumnName(safe, dto.orderByColumn)
      const direction = dto.isAsc === 'ascending' ? 'ASC' : 'DESC'
      orderClause = `ORDER BY \`${safeOrderCol}\` ${direction}`
    } else if (tableInfo?.sortingKey) {
      orderClause = `ORDER BY ${tableInfo.sortingKey}`
    }

    const take = dto.take ?? LIMIT
    const skip = dto.skip ?? 0

    const [countRows, rows] = await Promise.all([
      this.clickhouse.query<{ total: string }>(
        `SELECT count() AS total FROM \`${safe}\` ${whereClause}`,
        params,
      ),
      this.clickhouse.query(
        `SELECT * FROM \`${safe}\` ${whereClause} ${orderClause} LIMIT {lim:UInt32} OFFSET {off:UInt32}`,
        { ...params, lim: take, off: skip },
      ),
    ])

    const total = Number(countRows[0]?.total ?? 0)

    let columns: string[]
    if (rows.length > 0) {
      columns = Object.keys(rows[0])
    } else {
      const colResult = await this.clickhouse.query<{ columnName: string }>(
        `SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position`,
        { t: safe },
      )
      columns = colResult.map(c => c.columnName)
    }

    return { rows, total, columns }
  }

  // ========== 建表语句 ==========

  async getCreateSql(tableName: string) {
    const safe = await this.validateTableName(tableName)
    const rows = await this.clickhouse.query<{ statement: string }>(
      `SHOW CREATE TABLE \`${safe}\``,
    )
    return { tableName: safe, createSql: rows[0]?.statement ?? '' }
  }

  // ========== DDL 文件 ==========

  private readDdlFile(): string {
    const dir = env.clickhouseDdlDir || resolve(process.cwd(), '..', 'server_data', 'shared', 'clickhouse')
    const ddlPath = join(dir, 'clickhouse_ddl.sql')
    try {
      const raw = readFileSync(ddlPath, 'utf-8')
      // DDL 用 __DB__ 占位模板，按当前库名替换
      return raw.replace(/__DB__/g, env.clickhouseDatabase)
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      throw new ApiException('clickhouse_ddl.sql 文件不存在')
    }
  }

  getDdlContent() {
    const content = this.readDdlFile()
    return { content, database: env.clickhouseDatabase }
  }

  // ========== 执行 DDL ==========

  async executeDdl() {
    const content = this.readDdlFile()
    const currentDb = env.clickhouseDatabase
    const statements = splitSqlStatements(content)

    const results: {
      total: number
      executed: number
      skipped: number
      warnings: string[]
      errors: Array<{ sql: string; error: string }>
    } = { total: statements.length, executed: 0, skipped: 0, warnings: [], errors: [] }

    const skippedCloneTables = new Set<string>()

    for (const stmt of statements) {
      const targetDb = extractTargetDatabase(stmt)

      if (/^\s*CREATE\s+DATABASE\b/i.test(stmt)) { results.skipped++; continue }
      if (targetDb && targetDb !== currentDb) { results.skipped++; continue }
      if (!targetDb) { results.skipped++; continue }

      const alterDbTable = stmt.match(/ALTER\s+TABLE\s+(\w+\.\w+)/i)
      if (alterDbTable && skippedCloneTables.has(alterDbTable[1])) {
        results.skipped++
        continue
      }

      const cloneMatch = stmt.match(/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s+AS\s+(\w+)\.(\w+)/i)
      if (cloneMatch) {
        const [, fullTarget, sourceDb, sourceTable] = cloneMatch
        const sourceKey = `${sourceDb}.${sourceTable}`
        const sourceStmt = statements.find(s => {
          const m = s.match(/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s*\(/i)
          return m && m[1] === sourceKey
        })
        if (sourceStmt) {
          const rewritten = sourceStmt.replace(new RegExp(`\\b${sourceDb}\\.${sourceTable}\\b`), fullTarget)
          try {
            await this.clickhouse.command(rewritten)
            results.executed++
            continue
          } catch (e) {
            this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
            results.errors.push({
              sql: rewritten.length > 200 ? rewritten.slice(0, 200) + '...' : rewritten,
              error: e.message,
            })
            skippedCloneTables.add(fullTarget)
            continue
          }
        }
        results.skipped++
        skippedCloneTables.add(fullTarget)
        results.warnings.push(`跳过: DDL 中无 ${sourceKey} 的完整建表定义`)
        continue
      }

      try {
        await this.clickhouse.command(stmt)
        results.executed++
      } catch (e) {
        this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
        results.errors.push({
          sql: stmt.length > 200 ? stmt.slice(0, 200) + '...' : stmt,
          error: e.message,
        })
      }
    }

    // 自动补列
    const diff = await this.getSchemaDiff()
    for (const tableDiff of diff.diffs) {
      if (tableDiff.status === 'missing') continue
      for (const col of tableDiff.missingColumns) {
        const defaultClause = col.defaultKind ? ` ${col.defaultKind} ${col.defaultExpression}` : ''
        const alterSql = `ALTER TABLE \`${currentDb}\`.\`${tableDiff.tableName}\` ADD COLUMN IF NOT EXISTS \`${col.name}\` ${col.type}${defaultClause}`
        results.total++
        try {
          await this.clickhouse.command(alterSql)
          results.executed++
        } catch (e) {
          this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
          results.errors.push({ sql: alterSql, error: e.message })
        }
      }
      for (const tc of tableDiff.typeChanges) {
        results.warnings.push(`${tableDiff.tableName}.${tc.name} 类型不一致(期望 ${tc.expected}, 实际 ${tc.actual}), 需手动 MODIFY COLUMN`)
      }
      for (const dc of tableDiff.defaultChanges) {
        results.warnings.push(`${tableDiff.tableName}.${dc.name} 默认值不一致(期望 ${dc.expected}, 实际 ${dc.actual}), 需手动 MODIFY COLUMN`)
      }
      if (tableDiff.engineDiff) {
        results.warnings.push(`${tableDiff.tableName} 引擎不一致(期望 ${tableDiff.engineDiff.expected}, 实际 ${tableDiff.engineDiff.actual}), 需手动重建表`)
      }
      if (tableDiff.sortingKeyDiff) {
        results.warnings.push(`${tableDiff.tableName} 排序键不一致(期望 ${tableDiff.sortingKeyDiff.expected}, 实际 ${tableDiff.sortingKeyDiff.actual}), 需手动重建表`)
      }
      if (tableDiff.partitionKeyDiff) {
        results.warnings.push(`${tableDiff.tableName} 分区键不一致(期望 ${tableDiff.partitionKeyDiff.expected}, 实际 ${tableDiff.partitionKeyDiff.actual}), 需手动重建表`)
      }
      if (tableDiff.ttlDiff) {
        results.warnings.push(`${tableDiff.tableName} TTL 不一致(期望 ${tableDiff.ttlDiff.expected}, 实际 ${tableDiff.ttlDiff.actual}), 需手动 MODIFY TTL`)
      }
      if (tableDiff.extraColumns.length) {
        results.warnings.push(`${tableDiff.tableName} 实际多出列 ${tableDiff.extraColumns.join(', ')}(DDL 未定义, 不自动删除)`)
      }
    }

    for (const mv of diff.mvDiffs) {
      if (mv.status === 'missing') {
        results.warnings.push(`物化视图 ${mv.name} 缺失(DDL 有定义但库中没有), 需手动创建`)
      } else if (mv.status === 'drift') {
        if (mv.toTableDiff) results.warnings.push(`物化视图 ${mv.name} 目标表不一致(期望 ${mv.toTableDiff.expected}, 实际 ${mv.toTableDiff.actual}), 需手动重建`)
        if (mv.selectDiff) results.warnings.push(`物化视图 ${mv.name} SELECT 不一致, 需手动重建`)
      }
    }
    if (diff.unexpectedTables.length) {
      results.warnings.push(`DDL 外的额外表: ${diff.unexpectedTables.join(', ')}(不自动删除)`)
    }
    if (diff.unexpectedMvs.length) {
      results.warnings.push(`DDL 外的额外物化视图: ${diff.unexpectedMvs.join(', ')}(不自动删除)`)
    }

    this.logger.log(`DDL 执行完成: executed=${results.executed}, skipped=${results.skipped}, warnings=${results.warnings.length}, errors=${results.errors.length}`)
    return results
  }

  // ========== Schema 快照 ==========

  async getSchemaSnapshot() {
    const [tables, allColumns] = await Promise.all([
      this.clickhouse.query<{
        tableName: string
        engine: string
        engineFull: string
        partitionKey: string
        sortingKey: string
        primaryKey: string
        samplingKey: string
        createTableQuery: string
      }>(`
        SELECT
          name AS tableName, engine, engine_full AS engineFull,
          partition_key AS partitionKey, sorting_key AS sortingKey,
          primary_key AS primaryKey, sampling_key AS samplingKey,
          create_table_query AS createTableQuery
        FROM system.tables
        WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
        ORDER BY name
      `),
      this.clickhouse.query<{
        tableName: string; name: string; type: string; defaultKind: string; defaultExpression: string
      }>(`
        SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
        FROM system.columns WHERE database = currentDatabase()
        ORDER BY table, position
      `),
    ])

    const columnsByTable = new Map<string, Array<{ name: string; type: string; defaultKind: string; defaultExpression: string }>>()
    for (const col of allColumns) {
      let arr = columnsByTable.get(col.tableName)
      if (!arr) { arr = []; columnsByTable.set(col.tableName, arr) }
      arr.push({ name: col.name, type: col.type, defaultKind: col.defaultKind, defaultExpression: col.defaultExpression })
    }

    return {
      database: env.clickhouseDatabase,
      tables: tables.map(t => {
        const ttlMatch = t.createTableQuery.match(/TTL\s+(.+?)(?:\s+SETTINGS|\s*$)/i)
        return {
          tableName: t.tableName,
          engine: t.engine, engineFull: t.engineFull,
          partitionKey: t.partitionKey, sortingKey: t.sortingKey,
          primaryKey: t.primaryKey, samplingKey: t.samplingKey,
          ttlExpression: ttlMatch ? ttlMatch[1].trim() : '',
          columns: columnsByTable.get(t.tableName) ?? [],
          createTableSql: t.createTableQuery,
        }
      }),
    }
  }

  // ========== Schema Diff ==========

  async getSchemaDiff() {
    const content = this.readDdlFile()
    const currentDb = env.clickhouseDatabase

    const expectedTables = parseDdlForDatabase(content, currentDb)
    const expectedMvs = parseDdlMaterializedViews(content, currentDb)

    const [actualTables, actualColumns, actualMvs] = await Promise.all([
      this.clickhouse.query<{
        name: string; engine: string; engineFull: string; partitionKey: string; sortingKey: string; createTableQuery: string
      }>(`
        SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey,
               sorting_key AS sortingKey, create_table_query AS createTableQuery
        FROM system.tables WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
      `),
      this.clickhouse.query<{ table: string; name: string; type: string; defaultKind: string; defaultExpression: string }>(`
        SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
        FROM system.columns WHERE database = currentDatabase() ORDER BY table, position
      `),
      this.clickhouse.query<{ name: string; createTableQuery: string }>(`
        SELECT name, create_table_query AS createTableQuery
        FROM system.tables WHERE database = currentDatabase() AND engine = 'MaterializedView'
      `),
    ])

    const actualTableMap = new Map(actualTables.map(t => [t.name, t]))
    const actualColMap = new Map<string, Array<{ name: string; type: string; defaultKind: string; defaultExpression: string }>>()
    for (const col of actualColumns) {
      let arr = actualColMap.get(col.table)
      if (!arr) { arr = []; actualColMap.set(col.table, arr) }
      arr.push({ name: col.name, type: col.type, defaultKind: col.defaultKind, defaultExpression: col.defaultExpression })
    }

    const diffs: Array<{
      tableName: string
      status: 'ok' | 'missing' | 'drift'
      missingColumns: Array<{ name: string; type: string; defaultKind: string; defaultExpression: string }>
      typeChanges: Array<{ name: string; expected: string; actual: string }>
      defaultChanges: Array<{ name: string; expected: string; actual: string }>
      extraColumns: string[]
      engineDiff: { expected: string; actual: string } | null
      sortingKeyDiff: { expected: string; actual: string } | null
      partitionKeyDiff: { expected: string; actual: string } | null
      ttlDiff: { expected: string; actual: string } | null
    }> = []

    for (const [tableName, expected] of expectedTables) {
      const actualTable = actualTableMap.get(tableName)
      if (!actualTable) {
        diffs.push({
          tableName, status: 'missing',
          missingColumns: expected.columns, typeChanges: [], defaultChanges: [], extraColumns: [],
          engineDiff: null, sortingKeyDiff: null, partitionKeyDiff: null, ttlDiff: null,
        })
        continue
      }

      const actualCols = actualColMap.get(tableName) ?? []
      const actualColByName = new Map(actualCols.map(c => [c.name, c]))

      const missingColumns: Array<{ name: string; type: string; defaultKind: string; defaultExpression: string }> = []
      const typeChanges: Array<{ name: string; expected: string; actual: string }> = []
      const defaultChanges: Array<{ name: string; expected: string; actual: string }> = []

      for (const expCol of expected.columns) {
        const actual = actualColByName.get(expCol.name)
        if (!actual) {
          missingColumns.push(expCol)
        } else {
          if (normalizeType(expCol.type) !== normalizeType(actual.type)) {
            typeChanges.push({ name: expCol.name, expected: expCol.type, actual: actual.type })
          }
          const expDef = [expCol.defaultKind, expCol.defaultExpression].filter(Boolean).join(' ')
          const actDef = [actual.defaultKind, actual.defaultExpression].filter(Boolean).join(' ')
          if (normalizeDefault(expDef) !== normalizeDefault(actDef)) {
            defaultChanges.push({ name: expCol.name, expected: expDef || '(none)', actual: actDef || '(none)' })
          }
        }
      }

      const expectedColNames = new Set(expected.columns.map(c => c.name))
      const extraColumns = actualCols.filter(c => !expectedColNames.has(c.name)).map(c => c.name)

      const actualEnginePart = extractEnginePart(actualTable.engineFull)
      const engineDiff = normalizeEngine(expected.engineFull) !== normalizeEngine(actualEnginePart)
        ? { expected: expected.engineFull, actual: actualEnginePart } : null
      const sortingKeyDiff = expected.sortingKey && normalizeKey(expected.sortingKey) !== normalizeKey(actualTable.sortingKey)
        ? { expected: expected.sortingKey, actual: actualTable.sortingKey } : null
      const partitionKeyDiff = expected.partitionKey && normalizeKey(expected.partitionKey) !== normalizeKey(actualTable.partitionKey)
        ? { expected: expected.partitionKey, actual: actualTable.partitionKey } : null

      const actualTtl = extractTtlFromCreateQuery(actualTable.createTableQuery)
      const ttlDiff = (expected.ttl || actualTtl) && normalizeTtl(expected.ttl) !== normalizeTtl(actualTtl)
        ? { expected: expected.ttl || '(none)', actual: actualTtl || '(none)' } : null

      const hasDrift = missingColumns.length > 0 || typeChanges.length > 0 || defaultChanges.length > 0 || extraColumns.length > 0 || engineDiff || sortingKeyDiff || partitionKeyDiff || ttlDiff
      diffs.push({
        tableName, status: hasDrift ? 'drift' : 'ok',
        missingColumns, typeChanges, defaultChanges, extraColumns,
        engineDiff, sortingKeyDiff, partitionKeyDiff, ttlDiff,
      })
    }

    const expectedNames = new Set(expectedTables.keys())
    const unexpectedTables = actualTables.filter(t => !expectedNames.has(t.name)).map(t => t.name)

    const actualMvMap = new Map(actualMvs.map(mv => [mv.name, mv]))
    const mvDiffs: Array<{
      name: string
      status: 'ok' | 'missing' | 'drift'
      toTableDiff: { expected: string; actual: string } | null
      selectDiff: { expected: string; actual: string } | null
    }> = []
    for (const expected of expectedMvs) {
      const actual = actualMvMap.get(expected.name)
      if (!actual) {
        mvDiffs.push({ name: expected.name, status: 'missing', toTableDiff: null, selectDiff: null })
        continue
      }
      const actualTo = extractMvToTable(actual.createTableQuery)
      const toTableDiff = expected.toTable && actualTo && normalizeKey(expected.toTable) !== normalizeKey(actualTo)
        ? { expected: expected.toTable, actual: actualTo } : null
      const actualSelect = normalizeMvSelect(extractMvSelect(actual.createTableQuery))
      const expectedSelect = normalizeMvSelect(expected.selectBody)
      const selectDiff = expectedSelect && actualSelect && expectedSelect !== actualSelect
        ? { expected: expected.selectBody, actual: extractMvSelect(actual.createTableQuery) } : null
      const hasDrift = toTableDiff || selectDiff
      mvDiffs.push({ name: expected.name, status: hasDrift ? 'drift' : 'ok', toTableDiff, selectDiff })
    }

    const expectedMvNames = new Set(expectedMvs.map(mv => mv.name))
    const unexpectedMvs = actualMvs.filter(mv => !expectedMvNames.has(mv.name)).map(mv => mv.name)

    return { database: currentDb, diffs, unexpectedTables, mvDiffs, unexpectedMvs }
  }
}

// ========== SQL 解析工具函数 ==========

const splitSqlStatements = (sql: string): string[] => {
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

const extractTargetDatabase = (sql: string): string | null => {
  const createTable = sql.match(/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\./i)
  if (createTable) return createTable[1]

  const alterTable = sql.match(/ALTER\s+TABLE\s+(\w+)\./i)
  if (alterTable) return alterTable[1]

  const createMv = sql.match(/CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\./i)
  if (createMv) return createMv[1]

  return null
}

// ========== DDL 文件解析 ==========

interface ParsedColumn { name: string; type: string; defaultKind: string; defaultExpression: string }

interface ParsedTable {
  columns: ParsedColumn[]
  engineFull: string
  partitionKey: string
  sortingKey: string
  ttl: string
}

interface ParsedMaterializedView {
  name: string
  toTable: string
  selectBody: string
}

const parseDdlForDatabase = (content: string, targetDb: string): Map<string, ParsedTable> => {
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

const normalizeKey = (key: string): string => {
  let s = key.trim()
  if (s.startsWith('(') && s.endsWith(')')) s = s.slice(1, -1)
  return s.replace(/\s+/g, ' ').trim()
}

const DECIMAL_PRECISION: Record<number, number> = { 32: 9, 64: 18, 128: 38, 256: 76 }
const normalizeType = (type: string): string => {
  const m = type.match(/^Decimal(\d+)\((\d+)\)$/)
  if (m) {
    const precision = DECIMAL_PRECISION[Number(m[1])]
    if (precision) return `Decimal(${precision}, ${m[2]})`
  }
  const nm = type.match(/^(Nullable|LowCardinality|Array)\((.+)\)$/)
  if (nm) return `${nm[1]}(${normalizeType(nm[2])})`
  return type
}

const normalizeDefault = (def: string): string => def.replace(/\s+/g, ' ').trim().toLowerCase()

const extractEnginePart = (engineFull: string): string => {
  const match = engineFull.match(/^(\w+(?:\([^)]*\))?)/)
  return match ? match[1] : engineFull
}

const normalizeEngine = (engine: string): string => engine.replace(/\s+/g, '').replace(/\(\)$/, '')

const normalizeTtl = (ttl: string): string => {
  let s = ttl.replace(/\s+/g, ' ').trim().toLowerCase()
  s = s.replace(/interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year)/g,
    (_, n, unit) => `tointerval${unit}(${n})`)
  s = s.replace(/\s+delete\s*$/, '')
  return s
}

const extractTtlFromCreateQuery = (sql: string): string => {
  const match = sql.match(/\bTTL\s+(.+?)(?:\s+SETTINGS\b|\s*$)/i)
  return match ? match[1].trim() : ''
}

const extractMvToTable = (sql: string): string => {
  const match = sql.match(/\bTO\s+(?:\w+\.)?(\w+)/i)
  return match ? match[1] : ''
}

const extractMvSelect = (sql: string): string => {
  const match = sql.match(/\bAS\s+(SELECT\b.+)/is)
  return match ? match[1] : ''
}

const normalizeMvSelect = (select: string): string =>
  select
    .replace(/`/g, '')
    .replace(/\b\w+\./g, '')
    .replace(/\s+/g, ' ')
    .replace(/\s*,\s*/g, ', ')
    .replace(/\(\s+/g, '(')
    .replace(/\s+\)/g, ')')
    .trim()
    .toLowerCase()

const parseDdlMaterializedViews = (content: string, targetDb: string): ParsedMaterializedView[] => {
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
