import { Body, Controller, Delete, Get, Param, Post, Put, Query, StreamableFile } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import * as dtos from './gen.dto'
import { GenService } from './gen.service'
import { GenTable } from './gen.entities'

@ApiTags('代码生成')
@Controller('tool/gen')
export class GenController {
  constructor(private readonly genService: GenService) {}

  /* 已导入的生成表分页 */
  @Get('list')
  @decorators.RequiresPermissions('tool:gen:list')
  @decorators.ApiPaginatedResponse(GenTable)
  list(@Query(PaginationPipe) dto: dtos.ReqGenTableListDto) {
    return this.genService.list(dto)
  }

  /* 数据库待导入表分页 */
  @Get('db/list')
  @decorators.RequiresPermissions('tool:gen:list')
  dbList(@Query(PaginationPipe) dto: dtos.ReqDbTableListDto) {
    return this.genService.listDbTables(dto)
  }

  /* 预览生成代码：返回 { 路径: 源码 } */
  @Get('preview/:tableId')
  @decorators.RequiresPermissions('tool:gen:preview')
  async preview(@Param('tableId') tableId: number) {
    return await this.genService.preview(tableId)
  }

  /* 生成代码到磁盘 */
  @Get('genCode/:tableName')
  @decorators.RequiresPermissions('tool:gen:code')
  @decorators.Log({ title: '代码生成', businessType: decorators.BusinessTypeEnum.other })
  async genCode(@Param('tableName') tableName: string) {
    return await this.genService.genCode(tableName)
  }

  /* 同步数据库结构 */
  @Get('synchDb/:tableName')
  @decorators.RequiresPermissions('tool:gen:edit')
  async synchDb(@Param('tableName') tableName: string) {
    await this.genService.synchDb(tableName)
  }

  /* 批量生成代码打包 zip 下载（tables=a,b 查询参数），静态路由须在 :tableId 之前 */
  @Get('batchGenCode')
  @decorators.RequiresPermissions('tool:gen:code')
  @decorators.Log({ title: '代码生成', businessType: decorators.BusinessTypeEnum.other })
  async batchGenCode(@Query('tables') tables: string) {
    const buffer = await this.genService.batchGenCode((tables || '').split(',').filter(Boolean))
    return new StreamableFile(buffer, { type: 'application/zip', disposition: 'attachment; filename="qadmin.zip"' })
  }

  /* 表 + 字段详情（editTable 用：res.data = { info, rows, tables }） */
  @Get(':tableId')
  @decorators.RequiresPermissions('tool:gen:query')
  async getInfo(@Param('tableId') tableId: number) {
    const table = await this.genService.getInfo(tableId)
    return { info: table, rows: table.columns || [], tables: [] }
  }

  /* 导入表（tables=a,b 查询参数） */
  @Post('importTable')
  @decorators.RequiresPermissions('tool:gen:import')
  @decorators.Log({ title: '代码生成', businessType: decorators.BusinessTypeEnum.import })
  async importTable(@Query('tables') tables: string) {
    await this.genService.importTables((tables || '').split(',').filter(Boolean))
  }

  /* 修改生成配置 */
  @Put()
  @decorators.RequiresPermissions('tool:gen:edit')
  @decorators.Log({ title: '代码生成', businessType: decorators.BusinessTypeEnum.update })
  async update(@Body() dto: dtos.UpdateGenTableDto) {
    await this.genService.update(dto)
  }

  /* 删除生成配置（tableIds=a,b） */
  @Delete(':tableIds')
  @decorators.RequiresPermissions('tool:gen:remove')
  @decorators.Log({ title: '代码生成', businessType: decorators.BusinessTypeEnum.delete })
  async delete(@Param('tableIds') tableIds: string) {
    await this.genService.delete(tableIds.split(',').map(Number))
  }
}
