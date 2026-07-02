import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { SensitiveWordService } from './sys_sensitive_word.service'
import * as dtos from './system.dto'

@ApiTags('敏感词')
@ApiBearerAuth()
@Controller('system/sensitive-word')
export class SensitiveWordController {
  constructor(private readonly service: SensitiveWordService) {}

  @Get('list')
  @decorators.RequiresPermissions('system:sensitive-word:query')
  @ApiOperation({ summary: '分页查询敏感词' })
  async list(@Query(PaginationPipe) dto: dtos.ReqSysSensitiveWordListDto) {
    return this.service.list(dto)
  }

  @Post('test')
  @ApiOperation({ summary: '检测文本是否含敏感词' })
  async test(@Body() dto: dtos.ReqSysSensitiveTestDto) {
    const words = this.service.validate(dto.text)
    return { valid: words.length === 0, words, replaced: this.service.replace(dto.text) }
  }

  @Get(':id')
  @decorators.RequiresPermissions('system:sensitive-word:query')
  @ApiOperation({ summary: '敏感词详情' })
  async get(@Param('id') id: number) {
    return this.service.findById(id)
  }

  @Post()
  @decorators.RequiresPermissions('system:sensitive-word:add')
  @decorators.Log({ title: '敏感词', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增敏感词' })
  async add(@Body() dto: dtos.ReqAddSysSensitiveWordDto) {
    await this.service.add(dto)
  }

  @Put()
  @decorators.RequiresPermissions('system:sensitive-word:edit')
  @decorators.Log({ title: '敏感词', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑敏感词' })
  async update(@Body() dto: dtos.ReqUpdateSysSensitiveWordDto) {
    await this.service.update(dto)
  }

  @Delete(':ids')
  @decorators.RequiresPermissions('system:sensitive-word:remove')
  @decorators.Log({ title: '敏感词', businessType: decorators.BusinessTypeEnum.delete })
  @ApiOperation({ summary: '删除敏感词' })
  async delete(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.service.delete(ids)
  }
}
