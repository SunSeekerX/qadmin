/*
https://docs.nestjs.com/controllers#controllers
*/

import { Body, Controller, Delete, Get, Param, Post, Put, Query, StreamableFile } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { ApiException } from 'src/common/types'
import { PaginationPipe, UserInfoPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import { ReqAddSysPostDto, ReqSysPostListDto } from './system.dto'
import { DictService } from './sys_dict.service'
import { PostService } from './sys_post.service'
import { SysPost } from './system.entities'

@ApiTags('岗位管理')
@Controller('system/post')
export class PostController {
  constructor(
    private readonly postService: PostService,
    private readonly excelService: ExcelService,
    private readonly dictService: DictService,
  ) {}

  /* 新增岗位 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('system:post:add')
  @decorators.Log({
    title: '岗位管理',
    businessType: decorators.BusinessTypeEnum.insert,
  })
  async add(@Body() reqAddPostDto: ReqAddSysPostDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    const post = await this.postService.findByPostCode(reqAddPostDto.postCode)
    if (post) throw new ApiException('岗位编码已存在，请更换')
    reqAddPostDto.createBy = reqAddPostDto.updateBy = userName
    await this.postService.addOrUpdate(reqAddPostDto)
  }

  /* 分页查询岗位列表 */
  @Get('list')
  @decorators.RequiresPermissions('system:post:query')
  @decorators.ApiPaginatedResponse(SysPost)
  async list(@Query(PaginationPipe) reqPostListDto: ReqSysPostListDto) {
    return this.postService.list(reqPostListDto)
  }

  /* 通过id查询岗位 */
  @Get(':postId')
  @decorators.RequiresPermissions('system:post:query')
  @decorators.ApiDataResponse(decorators.typeEnum.object, SysPost)
  async one(@Param('postId') postId: number) {
    const post = await this.postService.findById(postId)
    return post
  }

  /* 修改岗位 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('system:post:edit')
  @decorators.Log({
    title: '岗位管理',
    businessType: decorators.BusinessTypeEnum.update,
  })
  async update(@Body() post: SysPost, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    post.updateBy = userName
    await this.postService.addOrUpdate(post)
  }

  /* 删除岗位 */
  @Delete(':postIds')
  @decorators.RequiresPermissions('system:post:remove')
  @decorators.Log({
    title: '岗位管理',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async delete(@Param('postIds') postIds: string) {
    await this.postService.delete(postIds.split(','))
  }

  /* 导出岗位 */
  @decorators.RepeatSubmit()
  @Post('export')
  @decorators.RequiresPermissions('system:post:export')
  @decorators.Keep()
  @decorators.Log({
    title: '岗位管理',
    businessType: decorators.BusinessTypeEnum.export,
    isSaveResponseData: false,
  })
  async export(@Body(PaginationPipe) reqPostListDto: ReqSysPostListDto) {
    const { rows } = await this.postService.list(reqPostListDto)
    const file = await this.excelService.export(SysPost, rows, (dictType) => this.dictService.getDictDataByDictType(dictType))
    return new StreamableFile(file)
  }
}
