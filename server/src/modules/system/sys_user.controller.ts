/*
https://docs.nestjs.com/controllers#controllers
*/

import {
  Body,
  Controller,
  Delete,
  Get,
  Param,
  Post,
  Put,
  Query,
  StreamableFile,
  UploadedFile,
  UseInterceptors,
} from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'
import { FileInterceptor } from '@nestjs/platform-express'

import * as decorators from 'src/common/decorators'
import { UserInfoPipe } from 'src/common/pipes'
import { ApiException } from 'src/common/types'
import { PaginationPipe } from 'src/common/pipes'
import { ExcelService } from 'src/modules/common/excel.service'
import { UPLOAD_MAX_FILE_SIZE, uploadFileFilter, excelImportFilter } from 'src/modules/common/upload.controller'
import { saveLocalUpload } from 'src/shared/file_storage'
import { env } from 'src/common/env'
import * as tenantContext from 'src/common/tenant_context'
import { ReqSysPostListDto, ResSysAuthRoleDto, ResSysUserDto, ResSysUserInfoDto } from './system.dto'
import { PostService } from './sys_post.service'
import { SysConfigService } from './sys_config.service'
import { DictService } from './sys_dict.service'
import * as dtos from './system.dto'
import { SysUser } from './system.entities'
import { SysUiPrefService, parsePageSizes } from './sys_ui_pref.service'
import { UserService } from './sys_user.service'

@ApiTags('用户管理')
@Controller('system/user')
export class UserController {
  constructor(
    private readonly userService: UserService,
    private readonly postService: PostService,
    private readonly excelService: ExcelService,
    private readonly sysConfigService: SysConfigService,
    private readonly dictService: DictService,
    private readonly uiPrefService: SysUiPrefService,
  ) {}

  /* 分页查询用户列表 */
  @Get('list')
  @decorators.DataScope({
    userAlias: 'user',
  })
  @decorators.RequiresPermissions('system:user:query')
  @decorators.ApiPaginatedResponse(SysUser)
  async list(@Query(PaginationPipe) reqUserListDto: dtos.ReqSysUserListDto, @decorators.DataScopeSql() sataScopeSql: string) {
    return this.userService.list(reqUserListDto, null, null, sataScopeSql)
  }

  /* 新增用户，获取选项 */
  @Get()
  @decorators.RequiresPermissions(['system:user:add', 'system:user:edit'])
  async getPostAndRole(): Promise<ResSysUserInfoDto> {
    const posts = await this.postService.list(new ReqSysPostListDto())
    const roles = await this.userService.listAllRoles()
    return {
      posts: posts.rows,
      roles,
    }
  }

  /* 获取用户信息 */
  @Get('profile')
  async profile(@decorators.User(decorators.UserEnum.userId) userId: number) {
    const user = await tenantContext.runIgnore(() => this.userService.userAllInfo(userId))
    const postGroup = user.posts.map((item) => item.postName).join('、')
    const roleGroup = user.roles.map((item) => item.roleName).join('、')
    return {
      user,
      postGroup,
      roleGroup,
    }
  }

  /* 更改个人用户信息 */
  @decorators.RepeatSubmit()
  @Put('profile')
  @decorators.Log({
    title: '用户管理',
    businessType: decorators.BusinessTypeEnum.update,
  })
  async updataProfile(@Body() reqUpdataSelfDto: dtos.ReqSysUpdataSelfDto, @decorators.User(decorators.UserEnum.userId) userId: number) {
    await this.userService.updataProfile(reqUpdataSelfDto, userId)
  }

  /* 更改个人密码 */
  @decorators.RepeatSubmit()
  @Put('profile/updatePwd')
  @decorators.Log({
    title: '用户管理',
    businessType: decorators.BusinessTypeEnum.update,
    isSaveRequestData: false,
  })
  async updateSelfPwd(
    @Body() reqUpdateSelfPwd: dtos.ReqSysUpdateSelfPwd,
    @decorators.User(decorators.UserEnum.userId) userId: number,
  ) {
    await this.userService.updateSelfPwd(reqUpdateSelfPwd, userId)
  }

  /* 上传头像 */
  @decorators.RepeatSubmit()
  @Post('profile/avatar')
  @UseInterceptors(FileInterceptor('avatarfile', { limits: { fileSize: UPLOAD_MAX_FILE_SIZE }, fileFilter: uploadFileFilter }))
  async avatar(
    @UploadedFile() file: Express.Multer.File,
    @decorators.User(decorators.UserEnum.userId) userId: number,
  ) {
    const url = await saveLocalUpload(file, env.uploadPath)
    const reqUpdataSelfDto = new dtos.ReqSysUpdataSelfDto()
    reqUpdataSelfDto.avatar = url
    await this.userService.updataProfile(reqUpdataSelfDto, userId)
    return {
      imgUrl: url,
    }
  }

  /* 个人分页偏好（挡位配置 + 各位置选择的 pageSize），登录即可访问；须声明在 :userId 通配路由之前 */
  @Get('pref/pagination')
  async paginationPref(@decorators.User(decorators.UserEnum.userId) userId: number) {
    const configValue = await this.sysConfigService.lazyFindByConfigKey('pagination_page_sizes_admin')
    return {
      pageSizes: parsePageSizes(configValue),
      pagination: await this.uiPrefService.getPagination(userId),
    }
  }

  /* 保存个人某位置选择的 pageSize */
  @Put('pref/pagination')
  async updatePaginationPref(
    @Body() reqPaginationPrefDto: dtos.ReqUpdatePaginationPrefDto,
    @decorators.User(decorators.UserEnum.userId) userId: number,
  ) {
    await this.uiPrefService.setPagination(userId, reqPaginationPrefDto.key, reqPaginationPrefDto.size)
  }

  /* 通过id查询用户信息 */
  @Get(':userId')
  @decorators.DataScope({ userAlias: 'user' })
  @decorators.RequiresPermissions('system:user:query')
  async one(@Param('userId') userId: number, @decorators.DataScopeSql() dataScopeSql: string): Promise<ResSysUserInfoDto> {
    const posts = await this.postService.list(new ReqSysPostListDto())
    const roles = await this.userService.listAllRoles()
    const user = (await this.userService.userAllInfo(userId, dataScopeSql)) as ResSysUserDto
    user.deptId = user.dept ? user.dept.deptId : null
    const postIds = user.posts.map((item) => item.postId)
    const roleIds = user.roles.map((item) => item.roleId)
    return {
      user,
      postIds,
      roleIds,
      posts: posts.rows,
      roles,
    }
  }

  /* 新增用户 */
  @decorators.RepeatSubmit()
  @Post()
  @decorators.RequiresPermissions('system:user:add')
  @decorators.Log({
    title: '用户管理',
    businessType: decorators.BusinessTypeEnum.insert,
  })
  async add(@Body() reqAddUserDto: dtos.ReqAddSysUserDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    const user = await this.userService.findOneByUserNameState(reqAddUserDto.userName)
    if (user) throw new ApiException('该用户名已存在，请更换')
    reqAddUserDto.createBy = reqAddUserDto.updateBy = userName
    await this.userService.addUser(reqAddUserDto)
  }

  /* 编辑用户 */
  @decorators.RepeatSubmit()
  @Put()
  @decorators.RequiresPermissions('system:user:edit')
  @decorators.Log({
    title: '用户管理',
    businessType: decorators.BusinessTypeEnum.update,
  })
  async update(@Body() reqUpdateUserDto: dtos.ReqUpdateSysUserDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    // 存在性校验(按 userId)与用户名排重(排除自身)统一在 service 内处理
    reqUpdateUserDto.updateBy = userName
    await this.userService.updateUser(reqUpdateUserDto)
  }

  /* 删除用户 */
  @Delete(':userIds')
  @decorators.RequiresPermissions('system:user:remove')
  @decorators.Log({
    title: '用户管理',
    businessType: decorators.BusinessTypeEnum.delete,
  })
  async delete(@Param('userIds') userIds: string, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    const userIdArr = userIds.split(',')
    await this.userService.delete(userIdArr, userName)
  }

  //重置密码
  @decorators.RepeatSubmit()
  @Put('resetPwd')
  @decorators.RequiresPermissions('system:user:resetPwd')
  async resetPwd(@Body() reqResetPwdDto: dtos.ReqSysResetPwdDto, @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string) {
    await this.userService.resetPwd(reqResetPwdDto.userId, reqResetPwdDto.password, userName)
  }

  /* 查询用户被分配的角色和角色列表 */
  @Get('authRole/:userId')
  @decorators.RequiresPermissions('system:user:edit')
  async authRole(@Param('userId') userId: number): Promise<ResSysAuthRoleDto> {
    return await this.userService.authRole(userId)
  }

  /* 给用户分配角色 */
  @decorators.RepeatSubmit()
  @Put('authRole')
  @decorators.RequiresPermissions('system:user:edit')
  async updateAuthRole(
    @Query() reqUpdateAuthRoleDto: dtos.ReqSysUpdateAuthRoleDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    const roleIdArr = reqUpdateAuthRoleDto.roleIds.split(',').map((item) => Number(item))
    await this.userService.updateAuthRole(reqUpdateAuthRoleDto.userId, roleIdArr, userName)
  }

  /* 改变用户状态 */
  @decorators.RepeatSubmit()
  @Put('changeStatus')
  @decorators.RequiresPermissions('system:user:edit')
  async changeStatus(
    @Body() reqChangeStatusDto: dtos.ReqSysUserChangeStatusDto,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    await this.userService.changeStatus(reqChangeStatusDto.userId, reqChangeStatusDto.status, userName)
  }

  /* 导出用户 */
  @decorators.RepeatSubmit()
  @decorators.DataScope({
    userAlias: 'user',
  })
  @Post('export')
  @decorators.RequiresPermissions('system:user:export')
  @decorators.Keep()
  @decorators.Log({
    title: '用户管理',
    businessType: decorators.BusinessTypeEnum.export,
    isSaveResponseData: false,
  })
  async export(@Body(PaginationPipe) reqUserListDto: dtos.ReqSysUserListDto, @decorators.DataScopeSql() dataScopeSql: string) {
    const { rows } = await this.userService.list(reqUserListDto, null, null, dataScopeSql)
    const file = await this.excelService.export(SysUser, rows, (dictType) => this.dictService.getDictDataByDictType(dictType))
    return new StreamableFile(file)
  }

  /* 下载模板 */
  @decorators.RepeatSubmit()
  @Post('importTemplate')
  @decorators.RequiresPermissions('system:user:import')
  @decorators.Keep()
  async importTemplate() {
    const file = await this.excelService.importTemplate(SysUser)
    return new StreamableFile(file)
  }

  /* 用户导入 */
  @decorators.RepeatSubmit()
  @Post('importData')
  @decorators.RequiresPermissions('system:user:import')
  @UseInterceptors(FileInterceptor('file', { limits: { fileSize: UPLOAD_MAX_FILE_SIZE }, fileFilter: excelImportFilter }))
  async importData(
    @UploadedFile() file: Express.Multer.File,
    @decorators.User(decorators.UserEnum.userName, UserInfoPipe) userName: string,
  ) {
    const data = await this.excelService.import(SysUser, file)
    await this.userService.insert(data, userName)
  }
}
