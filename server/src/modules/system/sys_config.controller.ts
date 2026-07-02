/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query, StreamableFile } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import { ReqAddSysConfigDto, ReqSysConfigListDto } from './system.dto'
import { SysConfig } from './system.entities'
import { SysConfigService } from './sys_config.service'
import { DictService } from './sys_dict.service'

@ApiTags('参数设置')
@Controller('system/config')
export class SysConfigController {
  constructor(
    private readonly sysConfigService: SysConfigService,
    private readonly excelService: ExcelService,
    private readonly dictService: DictService,
  ) {}

  /* 新增参数 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.Log({
    title: '参数设置',
    businessType: decorators.BusinessTypeEnum.insert,
  })
  @decorators.RequiresPermissions('system:config:add')
  async add(@Body() reqAddConfigDto: ReqAddSysConfigDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    reqAddConfigDto.createBy = reqAddConfigDto.updateBy = userName
    await this.sysConfigService.addOrUpdate(reqAddConfigDto)
  }

  /* 分页查询参数列表 */
  @Get('list')
  @decorators.RequiresPermissions('system:config:query')
  @decorators.ApiPaginatedResponse(SysConfig)
  async list(@Query(PaginationPipe) reqConfigListDto: ReqSysConfigListDto) {
    return await this.sysConfigService.list(reqConfigListDto)
  }

  /* 清除缓存 */
  @Delete('refreshCache')
  @decorators.RequiresPermissions('system:config:remove')
  @decorators.Log({
    title: '参数设置',
    businessType: decorators.BusinessTypeEnum.clean,
  })
  async refreshCache() {
    await this.sysConfigService.refreshCache()
  }

  /* 通过 configKey 查询参数(缓存查询) */
  // 无前端直接调用方，挂 config:query 防任意账号按 key 读配置(如 mon_diag_api_key)
  @Get('/configKey/:configKey')
  @decorators.RequiresPermissions('system:config:query')
  @decorators.ApiDataResponse(decorators.typeEnum.string, SysConfig)
  async oneByconfigKey(@Param('configKey') configKey: string) {
    const sysConfig = await this.sysConfigService.lazyFindByConfigKey(configKey)
    return sysConfig
  }

  /* 通过id查询参数 */
  @Get(':configId')
  @decorators.RequiresPermissions('system:config:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, SysConfig)
  async one(@Param('configId') configId: number) {
    const sysConfig = await this.sysConfigService.findById(configId)
    return sysConfig
  }

  /* 修改参数 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.Log({
    title: '参数设置',
    businessType: decorators.BusinessTypeEnum.update,
  })
  @decorators.RequiresPermissions('system:config:edit')
  async updata(@Body() sysConfig: SysConfig, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    sysConfig.updateBy = userName
    await this.sysConfigService.addOrUpdate(sysConfig)
  }

  /* 删除参数 */
  @Delete(':configIds')
  @decorators.Log({
    title: '参数设置',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  @decorators.RequiresPermissions('system:config:remove')
  async delete(@Param('configIds') configIds: string) {
    await this.sysConfigService.delete(configIds.split(','))
  }

  /* 导出 */
  @decorators.RepeatSubmit()
  @Post('export')
  @decorators.RequiresPermissions('system:config:export')
  @decorators.Log({
    title: '参数设置',
    businessType: decorators.BusinessTypeEnum.export,
  })
  @decorators.Keep()
  async export(@Body(PaginationPipe) reqConfigListDto: ReqSysConfigListDto) {
    const { rows } = await this.sysConfigService.list(reqConfigListDto)
    const file = await this.excelService.export(SysConfig, rows, (dictType) => this.dictService.getDictDataByDictType(dictType))
    return new StreamableFile(file)
  }
}
