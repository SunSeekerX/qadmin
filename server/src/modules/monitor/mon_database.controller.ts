import { Controller, Get, Param, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { RequiresRoles } from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { MonDatabaseService } from './mon_database.service'
import { ReqMonTableDataDto } from './monitor.dto'

@ApiTags('数据库浏览')
// 数据库行浏览=全库读(含凭据表)，锁超管(@RequiresRoles('admin'))；聚合资源指标仍走 monitor:resource:list
@Controller('monitor/database')
export class MonDatabaseController {
  constructor(private readonly databaseService: MonDatabaseService) {}

  // 所有表信息
  @Get('tables')
  @RequiresRoles('admin')
  async getTables() {
    return await this.databaseService.getTables()
  }

  // 表列信息
  @Get('columns/:tableName')
  @RequiresRoles('admin')
  async getColumns(@Param('tableName') tableName: string) {
    return await this.databaseService.getColumns(tableName)
  }

  // 表索引
  @Get('indexes/:tableName')
  @RequiresRoles('admin')
  async getIndexes(@Param('tableName') tableName: string) {
    return await this.databaseService.getIndexes(tableName)
  }

  // 表数据（分页）
  @Get('data/:tableName')
  @RequiresRoles('admin')
  async getData(@Param('tableName') tableName: string, @Query(PaginationPipe) dto: ReqMonTableDataDto) {
    return await this.databaseService.getTableData(tableName, dto)
  }

  // 建表语句
  @Get('create-sql/:tableName')
  @RequiresRoles('admin')
  async getCreateSql(@Param('tableName') tableName: string) {
    return await this.databaseService.getCreateSql(tableName)
  }

  // 结构漂移检测（只读）：entity 声明态 vs 库实际态。用于发现 init.sql 与实体不一致，看到差异去修 init.sql
  @Get('schema-diff')
  @RequiresRoles('admin')
  async getSchemaDiff() {
    return await this.databaseService.getSchemaDiff()
  }
}
