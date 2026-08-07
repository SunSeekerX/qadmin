import { Injectable } from '@nestjs/common'
import { InjectDataSource } from '@nestjs/typeorm'
import { DataSource } from 'typeorm'

import { ApiException } from 'src/common/types'
import { classifyMysqlStatement } from 'src/common/sql_statement_utils'
import { ReqMonTableDataDto } from './monitor.dto'

const LIMIT = 1000

@Injectable()
export class MonDatabaseService {
  constructor(
    @InjectDataSource() private readonly ds: DataSource,
  ) {}

  // 验证表名是否存在（防 SQL 注入）
  private async validateTableName(tableName: string): Promise<string> {
    const [result] = await this.ds.query(
      `SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?`,
      [tableName],
    )
    if (!result) throw new ApiException('表不存在')
    return result.TABLE_NAME
  }

  // 验证列名是否存在于指定表（防 SQL 注入）
  private async validateColumnName(tableName: string, columnName: string): Promise<string> {
    const [result] = await this.ds.query(
      `SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?`,
      [tableName, columnName],
    )
    if (!result) throw new ApiException('列不存在')
    return result.COLUMN_NAME
  }

  // 所有表元信息
  async getTables() {
    return this.ds.query(`
      SELECT
        TABLE_NAME as tableName,
        AUTO_INCREMENT as autoIncrement,
        UPDATE_TIME as updateTime,
        DATA_LENGTH as dataLength,
        INDEX_LENGTH as indexLength,
        ENGINE as engine,
        TABLE_ROWS as tableRows,
        TABLE_COMMENT as tableComment,
        CREATE_TIME as createTime
      FROM information_schema.TABLES
      WHERE TABLE_SCHEMA = DATABASE()
      ORDER BY TABLE_NAME
    `)
  }

  // 表列信息
  async getColumns(tableName: string) {
    const safe = await this.validateTableName(tableName)
    return this.ds.query(
      `SELECT
        COLUMN_NAME as columnName,
        COLUMN_TYPE as columnType,
        IS_NULLABLE as isNullable,
        COLUMN_DEFAULT as columnDefault,
        COLUMN_COMMENT as columnComment,
        COLUMN_KEY as columnKey,
        EXTRA as extra,
        ORDINAL_POSITION as ordinalPosition
      FROM information_schema.COLUMNS
      WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?
      ORDER BY ORDINAL_POSITION`,
      [safe],
    )
  }

  // 表索引
  async getIndexes(tableName: string) {
    const safe = await this.validateTableName(tableName)
    return this.ds.query(`SHOW INDEX FROM \`${safe}\``)
  }

  // 获取表的主键列名列表（支持复合主键，用于稳定排序兜底）
  private async getPrimaryKeyColumns(tableName: string): Promise<string[]> {
    const results = await this.ds.query(
      `SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION`,
      [tableName],
    )
    return results.map((r: any) => r.COLUMN_NAME)
  }

  // 表数据（分页+排序+过滤）
  async getTableData(tableName: string, dto: ReqMonTableDataDto) {
    const safe = await this.validateTableName(tableName)

    // 构建 WHERE 子句
    let whereClause = ''
    const params: any[] = []
    if (dto.filterColumn && dto.filterValue) {
      const safeCol = await this.validateColumnName(safe, dto.filterColumn)
      if (dto.filterMode === 'exact') {
        whereClause = `WHERE \`${safeCol}\` = ?`
        params.push(dto.filterValue)
      } else {
        whereClause = `WHERE \`${safeCol}\` LIKE ?`
        params.push(`%${dto.filterValue}%`)
      }
    }

    // 构建 ORDER BY 子句（始终追加全部主键列兜底保证稳定排序）
    const pkCols = await this.getPrimaryKeyColumns(safe)
    const pkSuffix = (dir: string) => pkCols.map(c => `\`${c}\` ${dir}`).join(', ')
    let orderClause = ''
    if (dto.orderByColumn) {
      const safeOrderCol = await this.validateColumnName(safe, dto.orderByColumn)
      const direction = dto.isAsc === 'ascending' ? 'ASC' : 'DESC'
      const pkExtra = pkCols.filter(c => c !== safeOrderCol)
      const suffix = pkExtra.length ? ', ' + pkExtra.map(c => `\`${c}\` ${direction}`).join(', ') : ''
      orderClause = `ORDER BY \`${safeOrderCol}\` ${direction}${suffix}`
    } else if (pkCols.length) {
      orderClause = `ORDER BY ${pkSuffix('ASC')}`
    }

    // COUNT 查询
    const [countResult] = await this.ds.query(
      `SELECT COUNT(*) as total FROM \`${safe}\` ${whereClause}`,
      params,
    )
    const total = Number(countResult.total)

    // 数据查询（分页）
    const take = dto.take ?? LIMIT
    const skip = dto.skip ?? 0
    const rows = await this.ds.query(
      `SELECT * FROM \`${safe}\` ${whereClause} ${orderClause} LIMIT ? OFFSET ?`,
      [...params, take, skip],
    )

    // 列名列表（空表时从 information_schema 获取）
    let columns: string[]
    if (rows.length > 0) {
      columns = Object.keys(rows[0])
    } else {
      const colResult = await this.ds.query(
        `SELECT COLUMN_NAME as columnName FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? ORDER BY ORDINAL_POSITION`,
        [safe],
      )
      columns = colResult.map((c: any) => c.columnName)
    }

    return { rows, total, columns }
  }

  // 建表语句
  async getCreateSql(tableName: string) {
    const safe = await this.validateTableName(tableName)
    const [result] = await this.ds.query(`SHOW CREATE TABLE \`${safe}\``)
    return { tableName: safe, createSql: result['Create Table'] }
  }

  // 结构漂移检测（只读）：entity 声明态 vs 库实际态的差异 = 「synchronize 若开启会执行什么」
  //
  // [人工决策-2026-08-05 10:52:31] 自 llysc db_migrate_mysql_diff.service.ts 摘出，只保留 diff 计算与展示，
  // 不搬执行器/previewId/迁移历史：本项目不做增量迁移（清库重建 init.sql），diff 的用途是发现
  // 「init.sql 与实体不一致」——CLAUDE.md 里手写的三大 churn 来源（可空性、整型宽度、column comment
  // 逐字一致）正是这里能自动算出来的。看到非空结果就去修 init.sql 本体，而不是在这里执行 DDL。
  //
  // 只读安全性：SchemaBuilder.log() 走 sqlMemoryMode 纯内存收集，只读 information_schema、
  // 不执行任何写语句，生产 DB_SYNCHRONIZE=false 下调用同样安全。
  // 必须用默认数据源：entity 全集与 synchronize 都只挂默认池，其他池的 entity 集合不全会漏表。
  async getSchemaDiff() {
    const sqlInMemory = await this.ds.driver.createSchemaBuilder().log()
    const statements = sqlInMemory.upQueries.map((query, index) => ({
      index,
      sql: query.query,
      category: classifyMysqlStatement(query.query),
    }))
    return {
      database: this.ds.options.database as string,
      total: statements.length,
      // 分类计数供前端做「安全/危险」概览：dangerous 意味着 init.sql 与实体的偏差需要人工判断谁才是对的
      dangerousCount: statements.filter(item => item.category === 'dangerous').length,
      statements,
    }
  }
}
