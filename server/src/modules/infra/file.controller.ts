import { Body, Controller, Delete, Get, Param, Post, Put, Query, Res, UploadedFile, UseInterceptors, ParseArrayPipe } from '@nestjs/common'
import { FileInterceptor } from '@nestjs/platform-express'
import { Response } from 'express'
import { ApiBearerAuth, ApiTags, ApiOperation, ApiConsumes } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { uploadFileFilter, UPLOAD_MAX_FILE_SIZE } from 'src/modules/common/upload.controller'
import { FileService } from './file.service'
import * as dtos from './infra.dto'

@ApiTags('文件管理')
@ApiBearerAuth()
@Controller('infra/file')
export class FileController {
  constructor(private readonly fileService: FileService) {}

  @Post('upload')
  @decorators.RequiresPermissions('infra:file:add')
  @UseInterceptors(FileInterceptor('file', { limits: { fileSize: UPLOAD_MAX_FILE_SIZE }, fileFilter: uploadFileFilter }))
  @ApiConsumes('multipart/form-data')
  @ApiOperation({ summary: '上传文件' })
  async upload(@UploadedFile() file: Express.Multer.File) {
    const record = await this.fileService.upload(file)
    return { id: record.id, name: record.name, url: record.url, size: record.size }
  }

  @Get('download/:id')
  @decorators.RequiresPermissions('infra:file:query')
  @ApiOperation({ summary: '下载文件' })
  async download(@Param('id') id: number, @Res() res: Response) {
    const { record, content } = await this.fileService.getContent(id)
    res.set({
      'Content-Type': record.type || 'application/octet-stream',
      'Content-Disposition': `attachment; filename="${encodeURIComponent(record.name)}"`,
    })
    res.send(content)
  }

  // ========== 存储配置（须在文件通用路由前声明，避免段冲突误判） ==========

  @Get('config/list')
  @decorators.RequiresPermissions('infra:file-config:query')
  @ApiOperation({ summary: '分页查询存储配置' })
  async configList(@Query(PaginationPipe) dto: dtos.ReqInfraFileConfigListDto) {
    return this.fileService.configList(dto)
  }

  @Post('config')
  @decorators.RequiresPermissions('infra:file-config:add')
  @decorators.Log({ title: '文件存储配置', businessType: decorators.BusinessTypeEnum.insert })
  @ApiOperation({ summary: '新增存储配置' })
  async addConfig(@Body() dto: dtos.ReqAddInfraFileConfigDto) {
    await this.fileService.addConfig(dto)
  }

  @Put('config')
  @decorators.RequiresPermissions('infra:file-config:edit')
  @decorators.Log({ title: '文件存储配置', businessType: decorators.BusinessTypeEnum.update })
  @ApiOperation({ summary: '编辑存储配置' })
  async updateConfig(@Body() dto: dtos.ReqUpdateInfraFileConfigDto) {
    await this.fileService.updateConfig(dto)
  }

  @Put('config/:id/master')
  @decorators.RequiresPermissions('infra:file-config:edit')
  @ApiOperation({ summary: '设为主配置' })
  async setMaster(@Param('id') id: number) {
    await this.fileService.setMaster(id)
  }

  @Delete('config/:ids')
  @decorators.RequiresPermissions('infra:file-config:remove')
  @ApiOperation({ summary: '删除存储配置' })
  async deleteConfig(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.fileService.deleteConfig(ids)
  }

  // ========== 文件 ==========

  @Get('list')
  @decorators.RequiresPermissions('infra:file:query')
  @ApiOperation({ summary: '分页查询文件' })
  async list(@Query(PaginationPipe) dto: dtos.ReqInfraFileListDto) {
    return this.fileService.fileList(dto)
  }

  @Delete(':ids')
  @decorators.RequiresPermissions('infra:file:remove')
  @decorators.Log({ title: '文件', businessType: decorators.BusinessTypeEnum.delete })
  @ApiOperation({ summary: '删除文件' })
  async delete(@Param('ids', new ParseArrayPipe({ items: Number, separator: ',' })) ids: number[]) {
    await this.fileService.deleteFile(ids)
  }
}
