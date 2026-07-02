/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query, StreamableFile } from '@nestjs/common'
import { ApiBearerAuth, ApiTags } from '@nestjs/swagger'

import { ApiException } from 'src/common/types'
import * as decorators from 'src/common/decorators'
import { PaginatedDto } from 'src/common/base_dto'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import { DictService } from './sys_dict.service'
import * as dtos from './system.dto'
import { SysDictData, SysDictType } from './system.entities'

@ApiTags('字典管理')
@ApiBearerAuth()
@Controller('system')
export class DictController {
  constructor(
    private readonly dictService: DictService,
    private readonly excelService: ExcelService,
  ) {}

  /* 新增字典类型 */
  @decorators.RepeatSubmit()
  @Post('dict/type')
  @decorators.RequiresPermissions('system:dict:add')
  async addType(@Body() reqAddDictTypeDto: dtos.ReqAddSysDictTypeDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddDictTypeDto.createBy = reqAddDictTypeDto.updateBy = userName
    await this.dictService.addOrUpdateType(reqAddDictTypeDto)
  }

  /* 分页查询字典类型列表 */
  @Get('dict/type/list')
  @decorators.RequiresPermissions('system:dict:query')
  @decorators.ApiPaginatedResponse(SysDictType)
  async typeList(@Query(PaginationPipe) reqDictTypeListDto: dtos.ReqSysDictTypeListDto): Promise<PaginatedDto<SysDictType>> {
    return this.dictService.typeList(reqDictTypeListDto)
  }

  /* 刷新缓存 */
  @Delete('dict/type/refreshCache')
  @decorators.RequiresPermissions('system:dict:remove')
  async refreshCache() {
    await this.dictService.refreshCache()
  }

  /* 通过ID查询字典类型 */
  @Get('/dict/type/optionselect')
  @decorators.RequiresPermissions('system:dict:query')
  async getOptionselect() {
    const getSysDictTypeDto = new dtos.ReqSysDictTypeListDto()
    const { rows } = await this.dictService.typeList(getSysDictTypeDto)
    return rows
  }

  /* 通过 id 查询字典类型 */
  @Get('/dict/type/:typeId')
  @decorators.RequiresPermissions('system:dict:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, SysDictType)
  async oneDictType(@Param('typeId') typeId: number) {
    const dictType = await this.dictService.findDictTypeById(typeId)
    return dictType
  }

  /* 删除字典类型 */
  @Delete('dict/type/:typeIds')
  @decorators.RequiresPermissions('system:dict:remove')
  async deleteDictType(@Param('typeIds') typeIds: string) {
    await this.dictService.deleteByDictIdArr(typeIds.split(','))
  }

  /* 编辑字典类型 */
  @decorators.RepeatSubmit()
  @Put('dict/type')
  @decorators.RequiresPermissions('system:dict:edit')
  async updateDictType(@Body() dictType: SysDictType, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    dictType.updateBy = userName
    await this.dictService.addOrUpdateType(dictType)
  }

  /* 通过字典类型查询字典数据 */
  // 字典项渲染(前端 useDict)全站通用，保持仅登录可访问，不挂细粒度权限，否则低权限用户页面下拉/标签渲染会失败
  @Get('dict/data/type/:dictType')
  async dictDataByDictType(@Param('dictType') dictType: string) {
    const dictDataArr = await this.dictService.getDictDataByDictType(dictType)
    return dictDataArr
  }

  /* 分页查询字典数据列表 */
  @Get('dict/data/list')
  @decorators.RequiresPermissions('system:dict:query')
  @decorators.ApiPaginatedResponse(SysDictData)
  async dictDataList(@Query(PaginationPipe) reqDictDataListDto: dtos.ReqSysDictDataListDto) {
    return await this.dictService.dictDataList(reqDictDataListDto)
  }

  /* 新增字典数据 */
  @decorators.RepeatSubmit()
  @Post('dict/data')
  @decorators.RequiresPermissions('system:dict:add')
  async addDictData(
    @Body() reqAddDictDataDto: dtos.ReqAddSysDictDataDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    const dictData = await this.dictService.getDictDataByTypeOrValue(
      reqAddDictDataDto.dictType,
      reqAddDictDataDto.dictValue,
    )
    if (dictData) throw new ApiException('该数据键值已存在，请更换')
    reqAddDictDataDto.createBy = reqAddDictDataDto.updateBy = userName
    await this.dictService.addOrUpdateDictData(reqAddDictDataDto)
  }

  /* 通过dictCode获取字典数据 */
  @Get('dict/data/:dictCode')
  @decorators.RequiresPermissions('system:dict:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, dtos.ReqUpdateSysDictDataDto)
  async oneDictData(@Param('dictCode') dictCode: number) {
    const dictData = await this.dictService.findDictDataById(dictCode)
    return dictData
  }

  /* 编辑字典数据 */
  @decorators.RepeatSubmit()
  @Put('dict/data')
  @decorators.RequiresPermissions('system:dict:edit')
  async updateDictData(
    @Body() reqUpdateDictDataDto: dtos.ReqUpdateSysDictDataDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    reqUpdateDictDataDto.updateBy = userName
    await this.dictService.addOrUpdateDictData(reqUpdateDictDataDto)
  }

  /* 删除字典数据 */
  @Delete('dict/data/:dictDatas')
  @decorators.RequiresPermissions('system:dict:remove')
  async deleteDictData(@Param('dictDatas') dictDatas: string) {
    await this.dictService.deleteDictDataByids(dictDatas.split(','))
  }

  /* 导出字典 */
  @decorators.RepeatSubmit()
  @Post('dict/type/export')
  @decorators.RequiresPermissions('system:dict:export')
  @decorators.Keep()
  @decorators.ApiPaginatedResponse(SysDictType)
  async export(@Body(PaginationPipe) reqDictTypeListDto: dtos.ReqSysDictTypeListDto) {
    const { rows } = await this.dictService.typeList(reqDictTypeListDto)
    const file = await this.excelService.export(SysDictType, rows, (dictType) => this.dictService.getDictDataByDictType(dictType))
    return new StreamableFile(file)
  }

  /* 导出字典 */
  @decorators.RepeatSubmit()
  @Post('dict/data/export')
  @decorators.RequiresPermissions('system:dict:export')
  @decorators.Keep()
  @decorators.ApiPaginatedResponse(SysDictType)
  async exportData(@Body(PaginationPipe) reqDictDataListDto: dtos.ReqSysDictDataListDto) {
    const { rows } = await this.dictService.dictDataList(reqDictDataListDto)
    const file = await this.excelService.export(SysDictData, rows, (dictType) => this.dictService.getDictDataByDictType(dictType))
    return new StreamableFile(file)
  }
}
