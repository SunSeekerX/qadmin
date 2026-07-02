import * as fs from 'fs'
import * as path from 'path'
import archiver from 'archiver'

import { Injectable } from '@nestjs/common'
import { InjectDataSource, InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { env } from 'src/common/env'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import * as gu from './gen_utils'
import * as templates from './gen_templates'
import * as dtos from './gen.dto'
import { GenTable, GenTableColumn } from './gen.entities'

@Injectable()
export class GenService {
  constructor(
    @InjectRepository(GenTable) private readonly tableRepository: Repository<GenTable>,
    @InjectRepository(GenTableColumn) private readonly columnRepository: Repository<GenTableColumn>,
    @InjectDataSource() private readonly dataSource: DataSource,
  ) {}

  private get dbName(): string {
    return env.dbDatabase
  }

  /* 已导入的生成表分页 */
  async list(dto: dtos.ReqGenTableListDto): Promise<PaginatedDto<GenTable>> {
    const where: FindOptionsWhere<GenTable> = {}
    if (dto.tableName) where.tableName = Like(`%${dto.tableName}%`)
    if (dto.tableComment) where.tableComment = Like(`%${dto.tableComment}%`)
    const [rows, total] = await this.tableRepository.findAndCount({ where, order: { tableId: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows, total }
  }

  /* 数据库中尚未导入的表（读 information_schema，手动分页） */
  async listDbTables(dto: dtos.ReqDbTableListDto): Promise<PaginatedDto<any>> {
    const params: any[] = [this.dbName]
    let sql =
      `SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime ` +
      `FROM information_schema.tables ` +
      `WHERE table_schema = ? AND table_name NOT IN ('gen_table', 'gen_table_column') ` +
      `AND table_name NOT IN (SELECT table_name FROM gen_table)`
    if (dto.tableName) {
      sql += ' AND table_name LIKE ?'
      params.push(`%${dto.tableName}%`)
    }
    if (dto.tableComment) {
      sql += ' AND table_comment LIKE ?'
      params.push(`%${dto.tableComment}%`)
    }
    sql += ' ORDER BY create_time DESC'
    const all = await this.dataSource.query(sql, params)
    const skip = dto.skip || 0
    const take = dto.take || 10
    return { rows: all.slice(skip, skip + take), total: all.length }
  }

  /* 表 + 字段详情 */
  async getInfo(tableId: number): Promise<GenTable> {
    const table = await this.tableRepository.findOneBy({ tableId })
    if (!table) throw new ApiException('生成配置不存在')
    table.columns = await this.columnRepository.find({ where: { tableId }, order: { sort: 'ASC' } })
    return table
  }

  /* 导入表（从 DB 读结构，建 gen_table + gen_table_column） */
  async importTables(tableNames: string[]): Promise<void> {
    for (const tableName of tableNames) {
      const exist = await this.tableRepository.findOneBy({ tableName })
      if (exist) continue
      const metaRows = await this.dataSource.query(
        'SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = ? AND table_name = ?',
        [this.dbName, tableName],
      )
      const tableComment = (metaRows[0] && metaRows[0].tableComment) || ''
      const businessName = gu.toCamelCase(gu.stripTablePrefix(tableName))
      const table = Object.assign(new GenTable(), {
        tableName,
        tableComment,
        className: gu.toPascalCase(gu.stripTablePrefix(tableName)),
        businessName,
        moduleName: 'system',
        functionName: tableComment || businessName,
        functionAuthor: '',
        tplCategory: 'crud',
        packageName: '',
        genType: '0',
        genPath: '/',
        treeCode: '',
        treeParentCode: '',
        treeName: '',
        subTableName: '',
        subTableFkName: '',
      })
      table.createTime = table.updateTime = new Date()
      const saved = await this.tableRepository.save(table)
      const dbCols = await this.readDbColumns(tableName)
      const columnEntities = dbCols.map((col, idx) => this.buildColumn(saved.tableId, col, idx + 1))
      if (columnEntities.length) await this.columnRepository.save(columnEntities)
    }
  }

  /* 修改生成配置（表字段 + 各列配置） */
  async update(dto: dtos.UpdateGenTableDto): Promise<void> {
    const exist = await this.tableRepository.findOneBy({ tableId: dto.tableId })
    if (!exist) throw new ApiException('生成配置不存在')
    await this.tableRepository.update(
      { tableId: dto.tableId },
      {
        tableComment: dto.tableComment,
        className: dto.className,
        functionName: dto.functionName,
        functionAuthor: dto.functionAuthor,
        remark: dto.remark,
        genType: dto.genType,
        genPath: dto.genPath,
        moduleName: dto.moduleName,
        businessName: dto.businessName,
        packageName: dto.packageName,
        parentMenuId: dto.parentMenuId,
        tplCategory: dto.tplCategory,
        treeCode: dto.treeCode,
        treeName: dto.treeName,
        treeParentCode: dto.treeParentCode,
        subTableName: dto.subTableName,
        subTableFkName: dto.subTableFkName,
        updateTime: new Date(),
      },
    )
    for (const col of dto.columns || []) {
      if (!col.columnId) continue
      await this.columnRepository.update(
        { columnId: col.columnId },
        {
          columnComment: col.columnComment,
          javaType: col.javaType,
          javaField: col.javaField,
          isInsert: col.isInsert,
          isEdit: col.isEdit,
          isList: col.isList,
          isQuery: col.isQuery,
          isRequired: col.isRequired,
          queryType: col.queryType,
          htmlType: col.htmlType,
          dictType: col.dictType,
          sort: col.sort,
          updateTime: new Date(),
        },
      )
    }
  }

  /* 删除生成配置（表 + 字段） */
  async delete(tableIds: number[]): Promise<void> {
    await this.tableRepository.delete({ tableId: In(tableIds) })
    await this.columnRepository.delete({ tableId: In(tableIds) })
  }

  /* 预览：返回 { 相对路径: 源码 } */
  async preview(tableId: number): Promise<Record<string, string>> {
    const table = await this.getInfo(tableId)
    return templates.renderAll(table, table.columns || [])
  }

  /* 生成到磁盘：gen_type=1 写 genPath，否则写 codegen-output/<业务名> */
  async genCode(tableName: string): Promise<{ path: string }> {
    const table = await this.tableRepository.findOneBy({ tableName })
    if (!table) throw new ApiException('未导入该表，请先导入')
    table.columns = await this.columnRepository.find({ where: { tableId: table.tableId }, order: { sort: 'ASC' } })
    const files = templates.renderAll(table, table.columns)
    const outDir = this.resolveOutDir(table)
    for (const [rel, content] of Object.entries(files)) {
      const full = path.join(outDir, rel)
      await fs.promises.mkdir(path.dirname(full), { recursive: true })
      await fs.promises.writeFile(full, content)
    }
    return { path: outDir }
  }

  /* 批量生成：多表代码打包成 zip Buffer 供下载 */
  async batchGenCode(tableNames: string[]): Promise<Buffer> {
    if (!tableNames.length) throw new ApiException('未选择要生成的表')
    const tables = await this.tableRepository.find({ where: { tableName: In(tableNames) } })
    if (!tables.length) throw new ApiException('未导入所选表，请先导入')
    const archive = archiver('zip', { zlib: { level: 9 } })
    const chunks: Buffer[] = []
    const done = new Promise<Buffer>((resolve, reject) => {
      archive.on('data', (chunk: Buffer) => chunks.push(chunk))
      archive.on('end', () => resolve(Buffer.concat(chunks)))
      archive.on('error', reject)
    })
    for (const table of tables) {
      table.columns = await this.columnRepository.find({ where: { tableId: table.tableId }, order: { sort: 'ASC' } })
      const files = templates.renderAll(table, table.columns)
      for (const [rel, content] of Object.entries(files)) archive.append(content, { name: rel })
    }
    archive.finalize()
    return done
  }

  // 生成输出目录限定在沙箱根(codegen-output)内：genType=1 的 genPath 作为沙箱内子路径解析，
  // 禁止用绝对路径 / .. 逃逸沙箱（防"代码生成权限"放大成服务端任意路径写文件）
  private resolveOutDir(table: GenTable): string {
    const sandboxRoot = path.resolve(process.cwd(), 'codegen-output')
    const sub =
      table.genType === '1' && table.genPath && table.genPath !== '/'
        ? table.genPath.replace(/^[/\\]+/, '')
        : table.businessName || 'gen'
    const outDir = path.resolve(sandboxRoot, sub)
    if (outDir !== sandboxRoot && !outDir.startsWith(sandboxRoot + path.sep)) {
      throw new ApiException('生成路径越界，必须位于 codegen-output 沙箱目录内')
    }
    return outDir
  }

  /* 同步数据库：新增列补入，删除列移除，已有列配置保留 */
  async synchDb(tableName: string): Promise<void> {
    const table = await this.tableRepository.findOneBy({ tableName })
    if (!table) throw new ApiException('未导入该表')
    const dbCols = await this.readDbColumns(tableName)
    const existing = await this.columnRepository.find({ where: { tableId: table.tableId } })
    const existingNames = new Set(existing.map((c) => c.columnName))
    const dbNames = new Set(dbCols.map((c) => c.columnName))
    const toAdd = dbCols.filter((c) => !existingNames.has(c.columnName)).map((c, idx) => this.buildColumn(table.tableId, c, existing.length + idx + 1))
    if (toAdd.length) await this.columnRepository.save(toAdd)
    const removeIds = existing.filter((c) => !dbNames.has(c.columnName)).map((c) => c.columnId)
    if (removeIds.length) await this.columnRepository.delete({ columnId: In(removeIds) })
  }

  // 读取某表的列结构（information_schema）
  private readDbColumns(tableName: string): Promise<any[]> {
    return this.dataSource.query(
      `SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, ` +
        `is_nullable AS isNullable, column_key AS columnKey, extra AS extra ` +
        `FROM information_schema.columns WHERE table_schema = ? AND table_name = ? ORDER BY ordinal_position`,
      [this.dbName, tableName],
    )
  }

  // DB 列 → GenTableColumn 实例（含默认勾选/类型推断）
  private buildColumn(tableId: number, dbCol: any, sort: number): GenTableColumn {
    const javaType = gu.mysqlToJavaType(dbCol.columnType)
    const isPk = dbCol.columnKey === 'PRI' ? '1' : '0'
    const isBase = gu.BASE_COLUMNS.has(dbCol.columnName)
    const column = Object.assign(new GenTableColumn(), {
      tableId,
      columnName: dbCol.columnName,
      columnComment: dbCol.columnComment || '',
      columnType: dbCol.columnType,
      javaType,
      javaField: gu.toCamelCase(dbCol.columnName),
      isPk,
      isIncrement: String(dbCol.extra || '').includes('auto_increment') ? '1' : '0',
      isRequired: dbCol.isNullable === 'NO' && isPk !== '1' && !isBase ? '1' : '0',
      isInsert: isPk === '1' ? '0' : '1',
      isEdit: isPk === '1' || isBase ? '0' : '1',
      isList: isBase ? '0' : '1',
      isQuery: '0',
      queryType: 'EQ',
      htmlType: gu.inferHtmlType(dbCol.columnName, javaType, gu.isTextType(dbCol.columnType)),
      dictType: '',
      sort,
    })
    column.createTime = column.updateTime = new Date()
    return column
  }
}
