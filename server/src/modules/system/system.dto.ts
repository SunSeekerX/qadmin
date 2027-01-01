// 系统模块 DTO 聚合（对齐 llysc system.dto.ts），实体见 system.entities.ts
// [人工决策-2026-06-20 12:37:04] system/monitor/infra 实体+DTO 各聚合为单文件、统一按模块加前缀(Sys/Mon)，推进 [人工决策-2026-06-19 16:18:05] 的类名前缀统一(表名已是 sys_ 前缀，本次仅改类名零 DB 影响)；controller/service 仍按域拆。改此结构前先与用户确认。

import { ApiHideProperty, ApiProperty, ApiPropertyOptional, OmitType } from '@nestjs/swagger'
import { Transform, Type } from 'class-transformer'
import { IsArray, IsInt, IsNotEmpty, IsNumber, IsObject, IsOptional, IsString, Max, MaxLength, Min } from 'class-validator'

import { PaginationDto, ParamsDto, TreeDataDto } from 'src/common/base_dto'
import { MAX_PAGE_SIZE, MIN_PAGE_SIZE } from 'src/common/pipes'
import { PositiveIntQuery } from 'src/common/req_utils'
import * as entities from './system.entities'

// ========== ReqAddSysConfigDto ==========

/* 新增 */
export class ReqAddSysConfigDto extends OmitType(entities.SysConfig, ['configId'] as const) {}

// ========== ReqSysConfigListDto ==========

/* 分页查询 */
export class ReqSysConfigListDto extends PaginationDto {
  @ApiProperty({ description: '参数名称', required: false }) @IsOptional() @IsString() configName?: string
  @ApiProperty({ description: '参数键名', required: false }) @IsOptional() @IsString() configKey?: string
  @ApiProperty({ description: '参数值', required: false }) @IsOptional() @IsString() configType?: string
  @ApiProperty({ description: '查询参数', required: false }) @IsOptional() @IsObject() params: ParamsDto
}

// ========== ReqSysDeptListDto ==========

export class ReqSysDeptListDto {
  @ApiProperty({ description: '部门名称', required: false }) @IsOptional() @IsString() deptName?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysDeptDto ==========

export class ReqAddSysDeptDto extends OmitType(entities.SysDept, ['deptId'] as const) {
  @ApiProperty({ description: '父部门Id' }) @Type() @IsNumber() parentId: number
}

// ========== ReqUpdateSysDept ==========

export class ReqUpdateSysDept extends entities.SysDept {
  @ApiProperty({ description: '父部门Id' }) @Type() @IsNumber() parentId: number
}

// ========== ResSysRoleDeptTreeselectDto ==========

export class ResSysRoleDeptTreeselectDto {
  @ApiProperty({ description: '选中的部门id数组' }) checkedKeys: number[]
  @ApiProperty({ description: '部门列表' }) depts: TreeDataDto[]
}

// ========== ReqAddSysDictTypeDto ==========

/* 新增字典类型 */
export class ReqAddSysDictTypeDto extends OmitType(entities.SysDictType, ['dictId'] as const) {}

// ========== ReqSysDictTypeListDto ==========

/* 查询字典类型list */
export class ReqSysDictTypeListDto extends PaginationDto {
  @ApiProperty({ description: '字典名称', required: false }) @IsOptional() @IsString() dictName?: string
  @ApiProperty({ description: '字典类型', required: false }) @IsOptional() @IsString() dictType?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
  @ApiProperty({ description: '查询参数', required: false }) @IsOptional() @IsObject() params?: ParamsDto
}

// ========== ReqSysDictDataListDto ==========

/* 查询字典数据 */
export class ReqSysDictDataListDto extends PaginationDto {
  @ApiProperty({ description: '字典类型' }) @IsString() dictType: string
  @ApiProperty({ description: '字典标签', required: false }) @IsOptional() @IsString() dictLabel: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status: string
}

// ========== ReqUpdateSysDictDataDto ==========

/* 编辑字典数据 */
export class ReqUpdateSysDictDataDto extends OmitType(entities.SysDictData, ['dictType'] as const) {
  @ApiProperty({ description: '字典类型' }) @IsString() dictType: string
}

// ========== ReqAddSysDictDataDto ==========

/* 新增字典数据 */
export class ReqAddSysDictDataDto extends OmitType(ReqUpdateSysDictDataDto, ['dictCode'] as const) {}

// ========== ReqSysMenuListDto ==========

export class ReqSysMenuListDto {
  @ApiProperty({ description: '菜单名称', required: false }) @IsOptional() @IsString() menuName?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysMenuDto ==========

export class ReqAddSysMenuDto extends OmitType(entities.SysMenu, ['menuId'] as const) {
  @ApiProperty({ description: '父部门Id' }) @Type() @IsNumber() parentId: number
}

// ========== ReqUpdateSysMenu ==========

export class ReqUpdateSysMenu extends entities.SysMenu {
  @ApiProperty({ description: '父部门Id' }) @Type() @IsNumber() parentId: number
}

// ========== ResSysRoleMenuTreeselectDto ==========

export class ResSysRoleMenuTreeselectDto {
  @ApiProperty({ description: '选中的菜单id数组' }) checkedKeys: number[]
  @ApiProperty({ description: '菜单列表' }) menus: TreeDataDto[]
}

// ========== SysRouter ==========

export class SysRouter {
  @ApiProperty({ description: '菜单Id' }) menuId: number
  @ApiProperty({ description: '父菜单Id' }) parentId: number
  @ApiProperty({ description: '路由名称', required: false }) name?: string
  @ApiProperty({ description: '路由路径', required: false }) path?: string
  @ApiProperty({ description: '是否隐藏', required: false }) hidden?: boolean
  @ApiProperty({ description: '重定向地址', required: false }) redirect?: string
  @ApiProperty({ description: '组件路径', required: false }) component?: string
  @ApiProperty({ description: '是否总是显示', required: false }) alwaysShow?: boolean
  @ApiProperty({ description: '路由元信息', required: false }) meta?: { title?: string; icon?: string; noCache?: boolean; link?: string | null }
  @ApiProperty({ description: '子路由', required: false }) children?: SysRouter[]
}

// ========== ReqSysUserListDto ==========

/* 分页查询用户 */
export class ReqSysUserListDto extends PaginationDto {
  @ApiProperty({ description: '用户名', required: false }) @IsOptional() @IsString() userName?: string
  @ApiProperty({ description: '手机号码', required: false }) @IsOptional() @IsString() phonenumber?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
  // [人工决策-2026-08-05 11:34:07] 筛选类 id 用 @Transform(PositiveIntQuery) 而非 @Type(() => Number)：
  // @Type 的 Number() 强转先于校验发生，'+1'/'1.0'/'1e3'/' 1 ' 都会被吞成合法整数；更要紧的是坏值
  // 静默退回 undefined 等于"不按部门筛"，列表悄悄变成全部部门、数字看着正常却是错的。判据收口在 req_utils
  @ApiProperty({ description: '部门Id', required: false }) @IsOptional() @Transform(PositiveIntQuery('deptId')) deptId?: number
  @ApiProperty({ description: '查询参数', required: false }) @IsOptional() @IsObject() params: ParamsDto
}

// ========== ReqAddSysUserDto ==========

/* 新增用户 */
export class ReqAddSysUserDto extends OmitType(entities.SysUser, ['userId'] as const) {
  @ApiProperty({ description: '部门Id', required: false }) @IsOptional() @Type() @IsNumber() deptId?: number
  @ApiProperty({ description: '岗位id数组' }) @IsArray() postIds: number[]
  @ApiProperty({ description: '角色Id数组' }) @IsArray() roleIds: number[]
}

// ========== ReqUpdateSysUserDto ==========

/* 编辑用户 */
export class ReqUpdateSysUserDto extends OmitType(entities.SysUser, ['password'] as const) {
  @ApiProperty({ description: '部门Id', required: false }) @IsOptional() @Type() @IsNumber() deptId?: number
  @ApiProperty({ description: '岗位id数组' }) @IsArray() postIds: number[]
  @ApiProperty({ description: '角色Id数组' }) @IsArray() roleIds: number[]
}

// ========== ReqSysResetPwdDto ==========

/* 更改密码 */
export class ReqSysResetPwdDto {
  @ApiProperty({ description: '用户ID' }) @IsNumber() userId: number
  @ApiProperty({ description: '新密码' }) @IsString() password: string
}

// ========== ReqSysUpdateAuthRoleDto ==========

/* 给用户分配角色 */
export class ReqSysUpdateAuthRoleDto {
  @ApiProperty({ description: '用户id' }) @Type() @IsNumber() userId: number
  @ApiProperty({ description: '角色Id数组' }) @IsString() roleIds: string
}

// ========== ReqSysUserChangeStatusDto ==========

/* 更改用户状态 */
export class ReqSysUserChangeStatusDto {
  @ApiProperty({ description: '用户id' }) @Type() @IsNumber() userId: number
  @ApiProperty({ description: '状态' }) @Type() @IsString() status: string
}

// ========== ReqSysUpdataSelfDto ==========

/* 更改自己的用户信息 */
export class ReqSysUpdataSelfDto {
  @ApiProperty({ description: '昵称', required: false }) @IsString() nickName?: string
  @ApiProperty({ description: '手机号码', required: false }) @IsString() phonenumber?: string
  @ApiProperty({ description: '邮箱', required: false }) @IsString() email?: string
  @ApiProperty({ description: '用户性别（0男 1女 2未知）', required: false }) @IsOptional() @IsString() sex?: string
  @ApiHideProperty() avatar: string
}

// ========== ReqSysUpdateSelfPwd ==========

/* 更改自己的用户信息 */
export class ReqSysUpdateSelfPwd {
  @ApiProperty({ description: '旧密码' }) @IsString() oldPassword: string
  @ApiProperty({ description: '旧密码' }) @IsString() newPassword: string
}

// ========== ResSysUserDto ==========

export class ResSysUserDto extends entities.SysUser {
  @ApiProperty({ description: '部门Id' }) declare deptId: number
}

// ========== ResSysUserInfoDto ==========

export class ResSysUserInfoDto {
  @ApiPropertyOptional({ description: '用户信息' }) user?: ResSysUserDto
  @ApiPropertyOptional({ description: '用户的岗位id数组' }) postIds?: number[]
  @ApiPropertyOptional({ description: '用户的角色Id数组' }) roleIds?: number[]
  @ApiProperty({ description: '下拉岗位数组' }) posts: entities.SysPost[]
  @ApiProperty({ description: '下拉角色数组' }) roles: entities.SysRole[]
}

// ========== ResSysHasRoleDto ==========

export class ResSysHasRoleDto extends entities.SysRole {
  @ApiProperty({ description: '用户是否有该角色' }) flag: boolean
}

// ========== ResSysAuthRoleDto ==========

export class ResSysAuthRoleDto {
  @ApiProperty({ description: '角色列表' }) roles: ResSysHasRoleDto[]
  @ApiProperty({ description: '用户信息' }) user: entities.SysUser
}

// ========== ReqUpdatePaginationPrefDto ==========

/* 保存个人分页偏好 */
export class ReqUpdatePaginationPrefDto {
  @ApiProperty({ description: '分页位置key' }) @IsNotEmpty() @IsString() @MaxLength(100) key: string
  @ApiProperty({ description: '每页条数' }) @Type(() => Number) @IsInt() @Min(MIN_PAGE_SIZE) @Max(MAX_PAGE_SIZE) size: number
}

// ========== ReqAddSysRoleDto ==========

/* 新增角色 */
export class ReqAddSysRoleDto extends OmitType(entities.SysRole, ['roleId'] as const) {
  @ApiProperty({ description: '菜单id数组' }) @IsArray() menuIds: number[]
}

// ========== ReqUpdateSysRoleDto ==========

/* 编辑角色 */
export class ReqUpdateSysRoleDto extends OmitType(ReqAddSysRoleDto, ['menuIds'] as const) {
  @ApiPropertyOptional({ description: '菜单id数组，未提供时保留原菜单权限' }) @IsOptional() @IsArray() menuIds?: number[]
  // 编辑必须带有效 roleId(>0)，否则 roleId=0/缺失会掉进 addOrUpdate 的新增分支产生"误创建"副作用
  @ApiProperty({ description: '角色id' }) @Type() @IsNumber() @Min(1) roleId: number
}

// ========== ReqSysDataScopeDto ==========

/* 分配数据权限 */
export class ReqSysDataScopeDto extends entities.SysRole {
  @ApiProperty({ description: '部门id数组' }) @IsArray() deptIds: number[]
}

// ========== ReqSysRoleListDto ==========

/* 分页查询 */
export class ReqSysRoleListDto extends PaginationDto {
  @ApiProperty({ description: '角色名称', required: false }) @IsOptional() @IsString() roleName?: string
  @ApiProperty({ description: '权限字符', required: false }) @IsOptional() @IsString() roleKey?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
  @ApiProperty({ description: '查询参数', required: false }) @IsOptional() @IsObject() params: ParamsDto
}

// ========== ReqSysRoleChangeStatusDto ==========

/* 改变角色状态 */
export class ReqSysRoleChangeStatusDto {
  @ApiProperty({ description: '角色id' }) @Type() @IsNumber() roleId: number
  @ApiProperty({ description: '状态值' }) @Type() @IsString() status: string
}

// ========== ReqSysAllocatedListDto ==========

export class ReqSysAllocatedListDto extends PaginationDto {
  @ApiProperty({ description: '角色Id' }) @Type() @IsNumber() roleId: number
  @ApiProperty({ description: '用户名', required: false }) @IsOptional() @IsString() userName?: string
  @ApiProperty({ description: '手机号', required: false }) @IsOptional() @IsString() phonenumber?: string
}

// ========== ReqSysCancelDto ==========

/* 单个取消用户角色授权 */
export class ReqSysCancelDto {
  @ApiProperty({ description: '角色ID' }) @Type() @IsNumber() roleId: number
  @ApiProperty({ description: '用户ID' }) @Type() @IsNumber() userId: number
}

// ========== ReqSysCancelAllDto ==========

/* 批量 取消/授权 用户角色授权 */
export class ReqSysCancelAllDto {
  @ApiProperty({ description: '角色Id' }) @Type() @IsNumber() roleId: number
  @ApiProperty({ description: '用户角色字符串拼接如 1,2,3' }) @Type() @IsString() userIds: string
}

// ========== ReqAddSysPostDto ==========

/* 新增岗位 */
export class ReqAddSysPostDto extends OmitType(entities.SysPost, ['postId'] as const) {}

// ========== ReqSysPostListDto ==========

/* 分页查询 */
export class ReqSysPostListDto extends PaginationDto {
  @ApiProperty({ description: '岗位编码', required: false }) @IsOptional() @IsString() postCode?: string
  @ApiProperty({ description: '岗位名称', required: false }) @IsOptional() @IsString() postName?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysNoticeDto ==========

export class ReqAddSysNoticeDto extends OmitType(entities.SysNotice, ['noticeId'] as const) {}

// ========== ReqSysNoeiceList ==========

export class ReqSysNoeiceList extends PaginationDto {
  @ApiProperty({ description: '广告标题', required: false }) @IsOptional() @IsString() noticeTitle: string
  @ApiProperty({ description: '创建人', required: false }) @IsOptional() @IsString() createBy: string
  @ApiProperty({ description: '公告类型', required: false }) @IsOptional() @IsString() noticeType: string
}

// ========== ReqAddSysMailAccountDto ==========

export class ReqAddSysMailAccountDto extends OmitType(entities.SysMailAccount, ['id'] as const) {}

// ========== ReqUpdateSysMailAccountDto ==========

export class ReqUpdateSysMailAccountDto extends ReqAddSysMailAccountDto {
  @ApiProperty({ description: '账号编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysMailAccountListDto ==========

export class ReqSysMailAccountListDto extends PaginationDto {
  @ApiProperty({ description: '邮箱', required: false }) @IsOptional() @IsString() mail?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysMailTemplateDto ==========

export class ReqAddSysMailTemplateDto extends OmitType(entities.SysMailTemplate, ['id'] as const) {}

// ========== ReqUpdateSysMailTemplateDto ==========

export class ReqUpdateSysMailTemplateDto extends ReqAddSysMailTemplateDto {
  @ApiProperty({ description: '模板编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysMailTemplateListDto ==========

export class ReqSysMailTemplateListDto extends PaginationDto {
  @ApiProperty({ description: '模板编码', required: false }) @IsOptional() @IsString() code?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqSysMailLogListDto ==========

export class ReqSysMailLogListDto extends PaginationDto {
  @ApiProperty({ description: '收件邮箱', required: false }) @IsOptional() @IsString() toMail?: string
  @ApiProperty({ description: '发送状态', required: false }) @IsOptional() @IsString() sendStatus?: string
}

// ========== ReqSendSysMailDto ==========

export class ReqSendSysMailDto {
  @ApiProperty({ description: '收件邮箱' }) @IsString() to: string
  @ApiProperty({ description: '模板编码' }) @IsString() templateCode: string
  @ApiProperty({ description: '模板参数', required: false }) @IsOptional() @IsObject() params?: Record<string, any>
}

// ========== ReqAddSysSmsChannelDto ==========

export class ReqAddSysSmsChannelDto extends OmitType(entities.SysSmsChannel, ['id'] as const) {}

// ========== ReqUpdateSysSmsChannelDto ==========

export class ReqUpdateSysSmsChannelDto extends ReqAddSysSmsChannelDto {
  @ApiProperty({ description: '渠道编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysSmsChannelListDto ==========

export class ReqSysSmsChannelListDto extends PaginationDto {
  @ApiProperty({ description: '签名', required: false }) @IsOptional() @IsString() signature?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysSmsTemplateDto ==========

export class ReqAddSysSmsTemplateDto extends OmitType(entities.SysSmsTemplate, ['id'] as const) {}

// ========== ReqUpdateSysSmsTemplateDto ==========

export class ReqUpdateSysSmsTemplateDto extends ReqAddSysSmsTemplateDto {
  @ApiProperty({ description: '模板编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysSmsTemplateListDto ==========

export class ReqSysSmsTemplateListDto extends PaginationDto {
  @ApiProperty({ description: '模板编码', required: false }) @IsOptional() @IsString() code?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqSysSmsLogListDto ==========

export class ReqSysSmsLogListDto extends PaginationDto {
  @ApiProperty({ description: '手机号', required: false }) @IsOptional() @IsString() mobile?: string
  @ApiProperty({ description: '发送状态', required: false }) @IsOptional() @IsString() sendStatus?: string
}

// ========== ReqSendSysSmsDto ==========

export class ReqSendSysSmsDto {
  @ApiProperty({ description: '手机号' }) @IsString() mobile: string
  @ApiProperty({ description: '模板编码' }) @IsString() templateCode: string
  @ApiProperty({ description: '模板参数', required: false }) @IsOptional() @IsObject() params?: Record<string, any>
}

// ========== ReqAddSysSocialClientDto ==========

/* 新增客户端 */
export class ReqAddSysSocialClientDto extends OmitType(entities.SysSocialClient, ['id'] as const) {}

// ========== ReqUpdateSysSocialClientDto ==========

/* 编辑客户端 */
export class ReqUpdateSysSocialClientDto extends ReqAddSysSocialClientDto {
  @ApiProperty({ description: '编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysSocialClientListDto ==========

/* 分页查询客户端 */
export class ReqSysSocialClientListDto extends PaginationDto {
  @ApiProperty({ description: '名称', required: false }) @IsOptional() @IsString() name?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqSysSocialLoginDto ==========

/* 社交登录 */
export class ReqSysSocialLoginDto {
  @ApiProperty({ description: '平台类型' }) @IsString() type: string
  @ApiProperty({ description: '授权码' }) @IsString() code: string
  @ApiProperty({ description: '回调地址' }) @IsString() redirectUri: string
}

// ========== ReqSysSocialBindDto ==========

/* 绑定第三方账号 */
export class ReqSysSocialBindDto extends ReqSysSocialLoginDto {}

// ========== ReqAddSysTenantDto ==========

/* 新增租户 */
export class ReqAddSysTenantDto extends OmitType(entities.SysTenant, ['tenantId', 'contactUserId'] as const) {
  @ApiProperty({ description: '管理员账号' }) @IsString() @IsNotEmpty() @MaxLength(30) username: string
  @ApiProperty({ description: '管理员密码' }) @IsString() @IsNotEmpty() password: string
}

// ========== ReqUpdateSysTenantDto ==========

/* 编辑租户 */
export class ReqUpdateSysTenantDto extends OmitType(entities.SysTenant, ['tenantId', 'contactUserId'] as const) {
  @ApiProperty({ description: '租户编号' }) @Type() @IsNumber() tenantId: number
}

// ========== ReqRegisterSysTenantDto ==========

/* 租户自助注册（公开，无需登录） */
export class ReqRegisterSysTenantDto {
  @ApiProperty({ description: '验证码 uuid' }) @IsString() @IsNotEmpty() uuid: string
  @ApiProperty({ description: '验证码' }) @IsString() @IsNotEmpty() code: string
  @ApiProperty({ description: '租户名' }) @IsString() @IsNotEmpty() @MaxLength(30) name: string
  @ApiProperty({ description: '联系人', required: false }) @IsOptional() @IsString() contactName?: string
  @ApiProperty({ description: '联系手机', required: false }) @IsOptional() @IsString() contactMobile?: string
  @ApiProperty({ description: '管理员账号' }) @IsString() @IsNotEmpty() @MaxLength(30) username: string
  @ApiProperty({ description: '管理员密码' }) @IsString() @IsNotEmpty() password: string
}

// ========== ReqSysTenantListDto ==========

/* 分页查询租户 */
export class ReqSysTenantListDto extends PaginationDto {
  @ApiProperty({ description: '租户名', required: false }) @IsOptional() @IsString() name?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysPackageDto ==========

/* 新增套餐 */
export class ReqAddSysPackageDto extends OmitType(entities.SysTenantPackage, ['packageId'] as const) {}

// ========== ReqUpdateSysPackageDto ==========

/* 编辑套餐 */
export class ReqUpdateSysPackageDto extends ReqAddSysPackageDto {
  @ApiProperty({ description: '套餐编号' }) @Type() @IsNumber() packageId: number
}

// ========== ReqSysPackageListDto ==========

/* 分页查询套餐 */
export class ReqSysPackageListDto extends PaginationDto {
  @ApiProperty({ description: '套餐名', required: false }) @IsOptional() @IsString() name?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqAddSysNotifyTemplateDto ==========

/* 新增模板 */
export class ReqAddSysNotifyTemplateDto extends OmitType(entities.SysNotifyTemplate, ['id'] as const) {}

// ========== ReqUpdateSysNotifyTemplateDto ==========

/* 编辑模板 */
export class ReqUpdateSysNotifyTemplateDto extends ReqAddSysNotifyTemplateDto {
  @ApiProperty({ description: '模板编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysNotifyTemplateListDto ==========

/* 分页查询模板 */
export class ReqSysNotifyTemplateListDto extends PaginationDto {
  @ApiProperty({ description: '模板名', required: false }) @IsOptional() @IsString() name?: string
  @ApiProperty({ description: '模板编码', required: false }) @IsOptional() @IsString() code?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqSysMyMessageListDto ==========

/* 我的消息分页 */
export class ReqSysMyMessageListDto extends PaginationDto {
  @ApiProperty({ description: '是否已读（0未读 1已读）', required: false }) @IsOptional() @IsString() readStatus?: string
}

// ========== ReqSysReadDto ==========

/* 标记已读 */
export class ReqSysReadDto {
  @ApiProperty({ description: '消息编号数组' }) @IsArray() ids: number[]
}

// ========== ReqSendSysNotifyDto ==========

/* 按模板发送站内信（测试/手动） */
export class ReqSendSysNotifyDto {
  @ApiProperty({ description: '模板编码' }) @IsString() templateCode: string
  @ApiProperty({ description: '接收用户编号' }) @Type() @IsNumber() userId: number
  @ApiProperty({ description: '模板参数', required: false }) @IsOptional() @IsObject() params?: Record<string, any>
}

// ========== ReqAddSysSensitiveWordDto ==========

/* 新增敏感词 */
export class ReqAddSysSensitiveWordDto extends OmitType(entities.SysSensitiveWord, ['id'] as const) {}

// ========== ReqUpdateSysSensitiveWordDto ==========

/* 编辑敏感词 */
export class ReqUpdateSysSensitiveWordDto extends ReqAddSysSensitiveWordDto {
  @ApiProperty({ description: '编号' }) @Type() @IsNumber() id: number
}

// ========== ReqSysSensitiveWordListDto ==========

/* 分页查询 */
export class ReqSysSensitiveWordListDto extends PaginationDto {
  @ApiProperty({ description: '敏感词', required: false }) @IsOptional() @IsString() word?: string
  @ApiProperty({ description: '状态', required: false }) @IsOptional() @IsString() status?: string
}

// ========== ReqSysSensitiveTestDto ==========

/* 检测文本 */
export class ReqSysSensitiveTestDto {
  @ApiProperty({ description: '待检测文本' }) @IsString() text: string
}
