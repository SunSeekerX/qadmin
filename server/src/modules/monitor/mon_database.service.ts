import { Injectable } from '@nestjs/common'
import { InjectDataSource } from '@nestjs/typeorm'
import { DataSource } from 'typeorm'

import { ApiException } from 'src/common/types'
import { diffMysqlSchema, loadMysqlBaseline } from './mysql_schema_diff'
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

  // init.sql 为目标；生成投影经过源摘要校验，不连接影子库、不执行任何 DDL/DML。
  async getSchemaDiff() {
    const baseline = await loadMysqlBaseline()
    const [tables, columns, indexes] = await Promise.all([
      this.ds.query(`SELECT TABLE_NAME AS tableName, ENGINE AS engine, TABLE_COLLATION AS tableCollation, TABLE_COMMENT AS tableComment, ROW_FORMAT AS rowFormat FROM information_schema.TABLES WHERE TABLE_SCHEMA=DATABASE() AND TABLE_TYPE='BASE TABLE' ORDER BY TABLE_NAME`),
      this.ds.query(`SELECT TABLE_NAME AS tableName, COLUMN_NAME AS columnName, COLUMN_TYPE AS columnType, IS_NULLABLE AS isNullable, COLUMN_DEFAULT AS columnDefault, COLUMN_COMMENT AS columnComment, EXTRA AS extra, IFNULL(COLLATION_NAME,'') AS collationName FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() ORDER BY TABLE_NAME, ORDINAL_POSITION`),
      this.ds.query(`SELECT TABLE_NAME AS tableName, INDEX_NAME AS indexName, NON_UNIQUE AS nonUnique, SEQ_IN_INDEX AS seqInIndex, IFNULL(COLUMN_NAME,'') AS columnName, SUB_PART AS subPart, INDEX_TYPE AS indexType, INDEX_COMMENT AS indexComment, IS_VISIBLE AS isVisible, IFNULL(COLLATION,'') AS collation FROM information_schema.STATISTICS WHERE TABLE_SCHEMA=DATABASE() ORDER BY TABLE_NAME, INDEX_NAME, SEQ_IN_INDEX`),
    ])
    return diffMysqlSchema(this.ds.options.database as string, baseline, tables, columns, indexes)
  }
}
