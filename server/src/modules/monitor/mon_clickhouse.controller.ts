import { Controller, Get, Param, Post, Query } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import { RequiresPermissions } from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { MonClickHouseService } from './mon_clickhouse.service'
import { ReqChTableDataDto } from './monitor.dto'

@ApiTags('ClickHouse 管理')
@Controller('monitor/clickhouse')
export class MonClickHouseController {
  constructor(private readonly clickhouseService: MonClickHouseService) {}

  @Get('tables')
  @RequiresPermissions('monitor:clickhouse:list')
  async getTables() {
    return await this.clickhouseService.getTables()
  }

  @Get('columns/:tableName')
  @RequiresPermissions('monitor:clickhouse:list')
  async getColumns(@Param('tableName') tableName: string) {
    return await this.clickhouseService.getColumns(tableName)
  }

  @Get('data/:tableName')
  @RequiresPermissions('monitor:clickhouse:list')
  async getTableData(@Param('tableName') tableName: string, @Query(PaginationPipe) dto: ReqChTableDataDto) {
    return await this.clickhouseService.getTableData(tableName, dto)
  }

  @Get('create-sql/:tableName')
  @RequiresPermissions('monitor:clickhouse:list')
  async getCreateSql(@Param('tableName') tableName: string) {
    return await this.clickhouseService.getCreateSql(tableName)
  }

  @Get('ddl-content')
  @RequiresPermissions('monitor:clickhouse:list')
  getDdlContent() {
    return this.clickhouseService.getDdlContent()
  }

  @Get('schema-snapshot')
  @RequiresPermissions('monitor:clickhouse:list')
  async getSchemaSnapshot() {
    return await this.clickhouseService.getSchemaSnapshot()
  }

  @Get('schema-diff')
  @RequiresPermissions('monitor:clickhouse:list')
  async getSchemaDiff() {
    return await this.clickhouseService.getSchemaDiff()
  }

  @Post('execute-ddl')
  @RequiresPermissions('monitor:clickhouse:ddl')
  async executeDdl() {
    return await this.clickhouseService.executeDdl()
  }
}
