// 系统模块实体聚合（对齐 llysc system.entities.ts），DTO 见 system.dto.ts
// [人工决策-2026-06-20 12:37:04] system/monitor/infra 实体+DTO 各聚合为单文件、统一按模块加前缀(Sys/Mon)，推进 [人工决策-2026-06-19 16:18:05] 的类名前缀统一(表名已是 sys_ 前缀，本次仅改类名零 DB 影响)；controller/service 仍按域拆。改此结构前先与用户确认。

import { ApiHideProperty } from '@nestjs/swagger'
import { Type } from 'class-transformer'
import { IsArray, IsBoolean, IsIn, IsNotEmpty, IsNumber, IsOptional, IsString, Matches, MaxLength } from 'class-validator'
import { Column, Entity, Index, PrimaryGeneratedColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'
import { Sensitive, SensitiveType } from 'src/common/sensitive'
import { TenantBaseEntity } from 'src/common/tenant_base_entity'
import { Excel } from 'src/modules/common/excel.decorator'
import { ExcelTypeEnum } from 'src/modules/common/excel.enum'

// ========== SysConfig ==========

@Entity({ name: 'sys_config' })
export class SysConfig extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'config_id', comment: '参数主键' }) @IsNumber() @Excel({ name: '参数主键' }) configId: number
  @Column({ name: 'config_name', length: 100, default: '', comment: '参数名称' }) @IsString() @Excel({ name: '参数名称' }) configName: string
  @Column({ name: 'config_key', length: 100, default: '', comment: '参数键名' }) @Excel({ name: '参数键名' }) @IsString() @MaxLength(100) configKey: string
  @Column({ name: 'config_value', length: 500, default: '', comment: '参数键值' }) @IsString() @MaxLength(500) @Excel({ name: '参数键值' }) configValue: string
  @Column({ name: 'config_type', type: 'char', length: 1, default: 'N', comment: '系统内置（Y是 N否）' }) @Excel({ name: '系统内置', dictType: 'sys_yes_no' }) @IsString() @IsIn(['Y', 'N']) configType: string
}

// ========== SysDept ==========

@Entity({ name: 'sys_dept' })
@Index('idx_tenant_id', ['tenantId'])
export class SysDept extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ name: 'dept_id', comment: '部门id', type: 'int' }) @Type() @IsNumber() deptId: number
  @Column({ name: 'dept_name', comment: '部门名称', default: '', length: 50 }) @IsString() deptName: string
  @Column({ name: 'order_num', comment: '显示顺序', default: 0 }) @IsNumber() orderNum: number
  @Column({ name: 'leader', comment: '负责人', length: 20, default: null }) @IsOptional() @IsString() leader?: string
  @Column({ name: 'phone', comment: '联系电话', length: 11, default: null }) @IsOptional() @IsString() phone?: string
  @Column({ name: 'email', comment: '邮箱', length: 50, default: null }) @IsOptional() @IsString() email?: string
  @Column({ name: 'status', comment: '部门状态（0正常 1停用）', length: 1, default: '0', type: 'char' }) @IsString() status: string
  @ApiHideProperty() @Column({ name: 'del_flag', comment: '删除标志（0代表存在 2代表删除）', length: 1, default: '0', type: 'char' }) delFlag: string
  @Column({ name: 'parent_dept_id', type: 'int', nullable: true, comment: '父部门ID' }) @IsOptional() @IsNumber() parentDeptId?: number
  @Column({ name: 'mpath', length: 255, default: '', comment: '树形物化路径（各级祖先ID以点结尾，如 1.3.5.）' }) @IsOptional() @IsString() mpath?: string
  // 程序属性：由 handleTree 组装，非数据库列
  @ApiHideProperty() children?: SysDept[]
}

// ========== SysMenu ==========

@Entity({ name: 'sys_menu' })
export class SysMenu extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'menu_id', comment: '菜单ID', type: 'int' }) @Type() @IsNumber() menuId: number
  @Column({ name: 'menu_name', comment: '菜单名称', length: 50 }) @IsString() menuName: string
  @Column({ name: 'order_num', comment: '显示顺序' }) @IsNumber() orderNum: number
  @Column({ name: 'path', comment: '路由地址', length: 200, default: '' }) @IsOptional() @IsString() path: string
  @Column({ name: 'component', comment: '组件路径', length: 255, default: null }) @IsOptional() @IsString() component?: string
  @Column({ name: 'query', comment: '路由参数', length: 255, default: null }) @IsOptional() @IsString() query?: string
  @Column({ name: 'is_frame', comment: '是否为外链（0是 1否）', type: 'int', default: 1 }) @IsOptional() @Type() @IsNumber() isFrame: number
  @Column({ name: 'is_cache', comment: '是否缓存（0缓存 1不缓存）', type: 'char', default: '0' }) @IsOptional() @Type() @IsNumber() isCache?: number
  @Column({ name: 'menu_type', comment: '菜单类型（M目录 C菜单 F按钮）', length: 1, type: 'char', default: '' }) @IsString() menuType: string
  @Column({ name: 'visible', comment: '菜单状态（0显示 1隐藏）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() visible?: string
  @Column({ name: 'status', comment: '菜单状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status?: string
  @Column({ name: 'perms', comment: '权限标识', length: 100, default: null }) @IsOptional() @IsString() perms?: string
  @Column({ name: 'icon', comment: '菜单图标', length: 100, type: 'char', default: '#' }) @IsOptional() @IsString() icon?: string
  @Column({ name: 'parent_menu_id', type: 'int', nullable: true, comment: '父菜单ID' }) @IsOptional() @IsNumber() parentMenuId?: number
  @Column({ name: 'mpath', length: 255, default: '', comment: '树形物化路径（各级祖先ID以点结尾，如 1.3.5.）' }) @IsOptional() @IsString() mpath?: string
  // 程序属性：由 handleTree 组装，非数据库列
  @ApiHideProperty() children?: SysMenu[]
}

// ========== SysUser ==========

@Entity({ name: 'sys_user' })
@Index('idx_tenant_id', ['tenantId'])
export class SysUser extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ name: 'user_id', comment: '用户ID' }) @Type() @IsNumber() @Excel({ name: '用户Id', type: ExcelTypeEnum.EXPORT }) userId: number
  @Column({ name: 'user_name', comment: '用户账号', length: 30 }) @IsString() @Excel({ name: '用户账号' }) userName: string
  @Column({ name: 'nick_name', comment: '用户昵称', length: 30 }) @IsString() @Excel({ name: '用户昵称' }) nickName: string
  @Column({ name: 'user_type', comment: '用户类型（00系统用户）', length: 2, default: '00' }) @IsOptional() @IsString() userType?: string
  @Column({ comment: '用户邮箱', length: 50, default: null }) @IsOptional() @IsString() email?: string
  @Column({ comment: '手机号码', length: 11, default: null }) @IsOptional() @IsString() @Excel({ name: '手机号码' }) phonenumber?: string
  @Column({ comment: '用户性别（0男 1女 2未知）', type: 'char', length: 1, default: '0' }) @IsOptional() @IsString() sex: string
  @Column({ comment: '头像地址', length: 100, default: '' }) @IsOptional() @IsString() avatar?: string
  @Column({ comment: '密码', length: 100, default: '', select: false }) @Excel({ type: ExcelTypeEnum.IMPORT, name: '密码' }) @IsString() password: string
  @ApiHideProperty() @Column({ comment: '盐加密', length: 100, default: '', select: false }) salt: string
  @Column({ comment: '帐号状态（0正常 1停用）', type: 'char', length: 1, default: '0' }) @IsString() @IsString() @Excel({ name: '帐号状态', dictType: 'sys_normal_disable' }) status: string
  @ApiHideProperty() @Column({ name: 'del_flag', comment: '删除标志（0代表存在 2代表删除）', type: 'char', length: 1, default: '0' }) delFlag: string
  @Column({ name: 'login_ip', comment: '最后登录IP', length: 128, default: '' }) @IsOptional() @IsString() loginIp?: string
  @Column({ name: 'login_date', comment: '最后登录时间', default: null }) @IsOptional() @IsString() loginDate?: Date
  @Column({ name: 'allow_multi_session', type: 'tinyint', default: 0 }) allowMultiSession: number
  @ApiHideProperty() @Column({ name: 'dept_dept_id', nullable: true, comment: '部门ID' }) @IsOptional() @IsNumber() deptId?: number
  // 程序属性：由 leftJoinAndMap 填充，非数据库列；关联表 sys_user_post / sys_user_role 由 service 手工读写
  @ApiHideProperty() dept?: SysDept
  @ApiHideProperty() posts?: SysPost[]
  @ApiHideProperty() roles?: SysRole[]
}

// ========== SysRole ==========

@Entity({ name: 'sys_role' })
@Index('idx_tenant_id', ['tenantId'])
export class SysRole extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ name: 'role_id', comment: '角色ID', type: 'int' }) @Type() @IsNumber() @Excel({ name: '角色ID' }) roleId: number
  @Column({ name: 'role_name', comment: '角色名称', length: 30 }) @IsString() @MaxLength(30) @Excel({ name: '角色名称' }) roleName: string
  @Column({ name: 'role_key', comment: '角色权限字符串', length: 100 }) @IsString() @IsNotEmpty() @MaxLength(100) @Excel({ name: '角色权限字符串' }) roleKey: string
  @Column({ name: 'role_sort', comment: '显示顺序' }) @IsNumber() @Excel({ name: '显示顺序' }) roleSort: number
  @Column({ name: 'data_scope', comment: '数据范围（1：全部数据权限 2：自定数据权限 3：本部门数据权限 4：本部门及以下数据权限 5：仅本人数据权限）', length: 1, type: 'char', default: '1' }) @IsOptional() @IsString() dataScope?: string
  @Column({ name: 'menu_check_strictly', comment: '菜单树选择项是否关联显示', type: 'boolean', default: true }) @IsBoolean() menuCheckStrictly: boolean
  @Column({ name: 'dept_check_strictly', comment: '菜单树选择项是否关联显示', type: 'boolean', default: true }) @IsBoolean() deptCheckStrictly: boolean
  @Column({ name: 'status', comment: '角色状态（0正常 1停用）', length: 1, type: 'char' }) @IsString() @Excel({ name: '角色状态', dictType: 'sys_normal_disable' }) status: string
  @Column({ name: 'del_flag', comment: '删除标志（0代表存在 2代表删除）', length: 1, type: 'char', default: '0' }) @ApiHideProperty() delFlag: string
  // 关联表 sys_role_menu / sys_role_dept / sys_user_role 由 service 手工读写，无 ORM 关系
}

// ========== SysPost ==========

@Entity({ name: 'sys_post' })
@Index('uk_post_code', ['postCode'], { unique: true })
@Index('idx_tenant_id', ['tenantId'])
export class SysPost extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ name: 'post_id', comment: '岗位ID' }) @Type() @IsNumber() @Excel({ name: '岗位ID' }) postId: number
  @Column({ name: 'post_code', comment: '岗位编码', length: 64 }) @IsString() @MaxLength(64) @Excel({ name: '岗位编码' }) postCode: string
  @Column({ name: 'post_name', comment: '岗位名称', length: 50 }) @IsString() @MaxLength(50) @Matches(/^(?!.*<script)/i) @Excel({ name: '岗位名称' }) postName: string
  @Column({ name: 'post_sort', comment: '显示顺序' }) @IsNumber() @Excel({ name: '显示顺序' }) postSort: number
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char' }) @IsString() @Excel({ name: '状态', dictType: 'sys_normal_disable' }) status: string
  // 关联表 sys_user_post 由 service 手工读写，无 ORM 关系
}

// ========== SysNotice ==========

@Entity({ name: 'sys_notice' })
@Index('idx_tenant_id', ['tenantId'])
export class SysNotice extends TenantBaseEntity {
  @PrimaryGeneratedColumn({ name: 'notice_id', comment: '公告id' }) @Type() @IsNumber() noticeId: number
  @Column({ name: 'notice_title', comment: '公告标题', length: 50 }) @IsString() @MaxLength(50) noticeTitle: string
  @Column({ name: 'notice_type', comment: '公告类型（1通知 2公告）', type: 'char', length: 1 }) @IsString() noticeType: string
  @Column({ name: 'notice_content', comment: '公告内容', type: 'longtext', default: null }) @IsOptional() @Type() @IsString() noticeContent: string
  @Column({ name: 'status', comment: '公告状态（0正常 1关闭）', type: 'char', default: '0', length: 1 }) @IsString() status: string
}

// ========== SysDictType ==========

@Entity({ name: 'sys_dict_type' })
@Index('uk_dict_type', ['dictType'], { unique: true })
export class SysDictType extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'dict_id', comment: '字典类型ID' }) @Type() @IsNumber() @Excel({ name: '字典编码' }) dictId: number
  @Column({ name: 'dict_name', comment: '字典名称', default: '', length: 100 }) @IsString() @Excel({ name: '字典名称' }) dictName: string
  @Column({ name: 'dict_type', comment: '字典类型', default: '', length: 100 }) @IsString() @MaxLength(100) @Excel({ name: '字典类型' }) dictType: string
  @Column({ comment: '状态（0正常 1停用）', type: 'char', default: 0, length: 1 }) @Excel({ name: '状态', dictType: 'sys_normal_disable' }) @IsString() status: string
}

// ========== SysDictData ==========

@Entity({ name: 'sys_dict_data' })
export class SysDictData extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'dict_data', comment: '字典编码' }) @Type() @IsNumber() @Excel({ name: '字典编码' }) dictCode: number
  @Column({ name: 'dict_sort', comment: '字典排序', default: 0 }) @IsNumber() @Excel({ name: '字典排序' }) dictSort: number
  @Column({ name: 'dict_label', length: '100', default: '', comment: '字典标签' }) @IsString() @Excel({ name: '字典标签' }) dictLabel: string
  @Column({ name: 'dict_value', length: '100', default: '', comment: '字典键值' }) @IsString() @Excel({ name: '字典键值' }) dictValue: string
  @Column({ name: 'css_class', length: '100', nullable: true, default: null, comment: '样式属性（其他样式扩展）' }) @IsOptional() @IsString() @Excel({ name: '样式属性（其他样式扩展）' }) cssClass?: string
  @Column({ name: 'list_class', length: '100', nullable: true, default: null, comment: '表格回显样式' }) @IsOptional() @IsString() @Excel({ name: '表格回显样式' }) listClass?: string
  @Column({ name: 'is_default', length: '1', type: 'char', default: 'N', comment: '是否默认（Y是 N否）' }) @IsOptional() @IsString() isDefault?: string
  @Column({ length: '1', type: 'char', default: '0', comment: '状态（0正常 1停用）' }) @Excel({ name: '状态', dictType: 'sys_normal_disable' }) @IsString() status: string
  @Column({ name: 'dict_type_dict_id', nullable: true, comment: '字典类型ID' }) @IsOptional() @IsNumber() dictTypeId?: number
  // 程序属性：由 innerJoinAndMapOne 填充，非数据库列
  @ApiHideProperty() dictType?: SysDictType
}

// ========== SysUiPref ==========

// 后台用户界面偏好（分页挡位记忆等），一行一个用户
// [人工决策-2026-06-11 17:31:00] 本项目纯管理后台无用户侧，偏好只用单一表 sys_ui_pref；分页 pageSize 按位置 key 记忆，登录用户存 DB
// 不继承 TenantBaseEntity：user_id 全局唯一且只按当前登录用户读写，无跨租户列表查询
@Entity({ name: 'sys_ui_pref' })
@Index('uk_sys_ui_pref_user', ['userId'], { unique: true })
export class SysUiPref extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '主键' }) id: number
  @Column({ name: 'user_id', comment: '后台用户ID' }) userId: number
  @Column({ name: 'pagination', type: 'text', nullable: true, comment: '分页偏好 JSON（{位置key: pageSize}）' }) pagination: string
}

// ========== SysTenant ==========

// 租户表，自身不隔离（@TenantIgnore），仅平台超管可操作
@Entity({ name: 'sys_tenant' })
@Index('uk_website', ['website'], { unique: true })
@Index('idx_name', ['name'])
export class SysTenant extends BaseEntity {
  // 系统内置租户的套餐编号标识
  static readonly PACKAGE_ID_SYSTEM = 0
  @PrimaryGeneratedColumn({ name: 'tenant_id', comment: '租户编号' }) @Type() @IsNumber() tenantId: number
  @Column({ name: 'name', comment: '租户名', length: 30 }) @IsString() @IsNotEmpty() @MaxLength(30) name: string
  @Column({ name: 'contact_name', comment: '联系人', length: 30, default: '' }) @IsOptional() @IsString() contactName: string
  @Column({ name: 'contact_mobile', comment: '联系手机', length: 30, default: '' }) @IsOptional() @IsString() contactMobile: string
  @Column({ name: 'website', comment: '绑定域名（NULL=未绑定，可多个；非空唯一）', length: 63, nullable: true, default: null }) @IsOptional() @IsString() website?: string
  @Column({ name: 'contact_user_id', comment: '联系人的用户编号', default: null }) @IsOptional() @ApiHideProperty() contactUserId: number
  @Column({ name: 'status', comment: '租户状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
  @Column({ name: 'package_id', comment: '租户套餐编号', default: 0 }) @Type() @IsNumber() packageId: number
  @Column({ name: 'expire_time', comment: '过期时间', type: 'datetime', default: null }) @IsOptional() expireTime: Date | string | null
  @Column({ name: 'account_count', comment: '账号数量', default: 0 }) @Type() @IsNumber() accountCount: number
  @Column({ name: 'del_flag', comment: '删除标志（0存在 2删除）', length: 1, type: 'char', default: '0' }) @ApiHideProperty() delFlag: string
}

// ========== SysTenantPackage ==========

// 租户套餐表，自身不隔离（@TenantIgnore）
// 套餐决定该租户的管理员能分配哪些菜单权限
@Entity({ name: 'sys_tenant_package' })
export class SysTenantPackage extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'package_id', comment: '套餐编号' }) @Type() @IsNumber() packageId: number
  @Column({ name: 'name', comment: '套餐名', length: 30 }) @IsString() name: string
  @Column({ name: 'status', comment: '套餐状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
  @Column({ name: 'menu_ids', comment: '关联的菜单编号', type: 'json' }) @IsArray() menuIds: number[]
  @Column({ name: 'del_flag', comment: '删除标志（0存在 2删除）', length: 1, type: 'char', default: '0' }) @ApiHideProperty() delFlag: string
}

// ========== SysSensitiveWord ==========

// 敏感词表，等价芋道 sensitive_word（全局共享，不隔离租户）
@Entity({ name: 'sensitive_word' })
@Index('idx_word', ['word'])
export class SysSensitiveWord extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'word', comment: '敏感词', length: 64 }) @IsString() @MaxLength(64) word: string
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysNotifyTemplate ==========

// 站内信模板，等价芋道 system_notify_template
@Entity({ name: 'notify_template' })
@Index('idx_code', ['code'])
export class SysNotifyTemplate extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '模板编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'name', comment: '模板名', length: 64 }) @IsString() name: string
  @Column({ name: 'code', comment: '模板编码', length: 64 }) @IsString() code: string
  @Column({ name: 'nickname', comment: '发送人昵称', length: 64, default: '' }) @IsOptional() @IsString() nickname: string
  @Column({ name: 'content', comment: '模板内容', type: 'text' }) @IsString() content: string
  @Column({ name: 'type', comment: '分类', length: 32, default: 'system' }) @IsOptional() @IsString() type: string
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysNotifyMessage ==========

// 站内信消息，等价芋道 system_notify_message（按 userId 归属，程序关联）
@Entity({ name: 'notify_message' })
@Index('idx_user_id', ['userId'])
export class SysNotifyMessage extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '消息编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'user_id', comment: '接收用户编号', default: 0 }) userId: number
  @Column({ name: 'template_id', comment: '模板编号', default: 0 }) templateId: number
  @Column({ name: 'template_code', comment: '模板编码', length: 64, default: '' }) @IsString() templateCode: string
  @Column({ name: 'template_nickname', comment: '发送人昵称', length: 64, default: '' }) templateNickname: string
  @Column({ name: 'template_content', comment: '渲染后内容', type: 'text' }) templateContent: string
  @Column({ name: 'template_type', comment: '分类', length: 32, default: 'system' }) templateType: string
  @Column({ name: 'read_status', comment: '是否已读（0未读 1已读）', length: 1, type: 'char', default: '0' }) readStatus: string
  @Column({ name: 'read_time', comment: '阅读时间', type: 'datetime', default: null }) readTime: Date
}

// ========== SysSmsChannel ==========

// 短信渠道，等价芋道 system_sms_channel
@Entity({ name: 'sms_channel' })
export class SysSmsChannel extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '渠道编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'signature', comment: '短信签名', length: 64, default: '' }) @IsOptional() @IsString() signature: string
  @Column({ name: 'code', comment: '渠道编码', length: 32 }) @IsString() code: string
  @Column({ name: 'api_url', comment: '网关地址', length: 255, default: '' }) @IsOptional() @IsString() apiUrl: string
  @Column({ name: 'api_key', comment: 'accessKey', length: 128, default: '' }) @Sensitive(SensitiveType.password) @IsOptional() @IsString() apiKey: string
  @Column({ name: 'api_secret', comment: 'accessSecret', length: 256, default: '' }) @Sensitive(SensitiveType.password) @IsOptional() @IsString() apiSecret: string
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysSmsTemplate ==========

// 短信模板，等价芋道 system_sms_template，程序关联 channel_id
@Entity({ name: 'sms_template' })
@Index('idx_code', ['code'])
export class SysSmsTemplate extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '模板编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'code', comment: '模板编码', length: 64 }) @IsString() code: string
  @Column({ name: 'name', comment: '模板名', length: 64, default: '' }) @IsOptional() @IsString() name: string
  @Column({ name: 'content', comment: '模板内容', type: 'text' }) @IsString() content: string
  @Column({ name: 'api_template_id', comment: '渠道侧模板ID', length: 64, default: '' }) @IsOptional() @IsString() apiTemplateId: string
  @Column({ name: 'channel_id', comment: '渠道编号', default: 0 }) @Type() @IsNumber() channelId: number
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysSmsLog ==========

// 短信发送日志（日志表，按约定不继承 BaseEntity）
@Entity({ name: 'sms_log' })
@Index('idx_mobile', ['mobile'])
export class SysSmsLog {
  @PrimaryGeneratedColumn({ name: 'id', comment: '日志编号' }) id: number
  @Column({ name: 'channel_id', comment: '渠道编号', default: 0 }) channelId: number
  @Column({ name: 'template_id', comment: '模板编号', default: 0 }) templateId: number
  @Column({ name: 'template_code', comment: '模板编码', length: 64, default: '' }) templateCode: string
  @Column({ name: 'mobile', comment: '手机号', length: 20, default: '' }) mobile: string
  @Column({ name: 'content', comment: '渲染后内容', type: 'text', nullable: true }) content: string
  @Column({ name: 'params', comment: '参数 JSON', type: 'text', nullable: true }) params: string
  @Column({ name: 'send_status', comment: '发送状态（0待发 1成功 2失败）', length: 1, type: 'char', default: '0' }) sendStatus: string
  @Column({ name: 'error_msg', comment: '失败原因', length: 512, default: '' }) errorMsg: string
  @Column({ name: 'create_time', comment: '创建时间', type: 'datetime' }) createTime: Date
}

// ========== SysMailAccount ==========

// 邮箱账号，等价芋道 system_mail_account（SMTP 发件账号）
@Entity({ name: 'mail_account' })
export class SysMailAccount extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '账号编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'name', comment: '别名', length: 64, default: '' }) @IsOptional() @IsString() name: string
  @Column({ name: 'mail', comment: '发件邮箱', length: 128 }) @IsString() mail: string
  @Column({ name: 'username', comment: 'SMTP 用户名', length: 128, default: '' }) @IsOptional() @IsString() username: string
  @Column({ name: 'password', comment: 'SMTP 密码', length: 256, default: '' }) @Sensitive(SensitiveType.password) @IsOptional() @IsString() password: string
  @Column({ name: 'host', comment: 'SMTP 主机', length: 128, default: '' }) @IsString() host: string
  @Column({ name: 'port', comment: 'SMTP 端口', default: 465 }) @Type() @IsNumber() port: number
  @Column({ name: 'ssl', comment: '是否SSL（0否 1是）', length: 1, type: 'char', default: '1' }) @IsOptional() @IsString() ssl: string
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysMailTemplate ==========

// 邮件模板，等价芋道 system_mail_template，程序关联 account_id
@Entity({ name: 'mail_template' })
@Index('idx_code', ['code'])
export class SysMailTemplate extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '模板编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'code', comment: '模板编码', length: 64 }) @IsString() code: string
  @Column({ name: 'name', comment: '模板名', length: 64, default: '' }) @IsOptional() @IsString() name: string
  @Column({ name: 'nickname', comment: '发件人昵称', length: 64, default: '' }) @IsOptional() @IsString() nickname: string
  @Column({ name: 'title', comment: '邮件主题', length: 255, default: '' }) @IsString() title: string
  @Column({ name: 'content', comment: '邮件正文', type: 'text' }) @IsString() content: string
  @Column({ name: 'account_id', comment: '账号编号', default: 0 }) @Type() @IsNumber() accountId: number
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysMailLog ==========

// 邮件发送日志（日志表，按约定不继承 BaseEntity）
@Entity({ name: 'mail_log' })
@Index('idx_to_mail', ['toMail'])
export class SysMailLog {
  @PrimaryGeneratedColumn({ name: 'id', comment: '日志编号' }) id: number
  @Column({ name: 'account_id', comment: '账号编号', default: 0 }) accountId: number
  @Column({ name: 'template_id', comment: '模板编号', default: 0 }) templateId: number
  @Column({ name: 'template_code', comment: '模板编码', length: 64, default: '' }) templateCode: string
  @Column({ name: 'to_mail', comment: '收件邮箱', length: 128, default: '' }) toMail: string
  @Column({ name: 'title', comment: '主题', length: 255, default: '' }) title: string
  @Column({ name: 'content', comment: '正文', type: 'text', nullable: true }) content: string
  @Column({ name: 'send_status', comment: '发送状态（0待发 1成功 2失败）', length: 1, type: 'char', default: '0' }) sendStatus: string
  @Column({ name: 'error_msg', comment: '失败原因', length: 512, default: '' }) errorMsg: string
  @Column({ name: 'create_time', comment: '创建时间', type: 'datetime' }) createTime: Date
}

// ========== SysSocialClient ==========

// 社交登录客户端配置，等价芋道 system_social_client（通用 OAuth2，字段名可配以适配各平台）
@Entity({ name: 'social_client' })
@Index('idx_type', ['type'])
export class SysSocialClient extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'name', comment: '名称', length: 64, default: '' }) @IsOptional() @IsString() name: string
  @Column({ name: 'type', comment: '平台类型', length: 32 }) @IsString() type: string
  @Column({ name: 'client_id', comment: 'clientId', length: 256, default: '' }) @IsString() clientId: string
  @Column({ name: 'client_secret', comment: 'clientSecret', length: 256, default: '' }) @Sensitive(SensitiveType.password) @IsString() clientSecret: string
  @Column({ name: 'authorize_url', comment: '授权地址', length: 512, default: '' }) @IsString() authorizeUrl: string
  @Column({ name: 'token_url', comment: '令牌地址', length: 512, default: '' }) @IsString() tokenUrl: string
  @Column({ name: 'user_info_url', comment: '用户信息地址', length: 512, default: '' }) @IsString() userInfoUrl: string
  @Column({ name: 'scope', comment: '授权范围', length: 128, default: '' }) @IsOptional() @IsString() scope: string
  @Column({ name: 'openid_field', comment: 'openid 字段名', length: 64, default: 'id' }) @IsOptional() @IsString() openidField: string
  @Column({ name: 'nickname_field', comment: '昵称字段名', length: 64, default: 'name' }) @IsOptional() @IsString() nicknameField: string
  @Column({ name: 'avatar_field', comment: '头像字段名', length: 64, default: 'avatar_url' }) @IsOptional() @IsString() avatarField: string
  @Column({ name: 'status', comment: '状态（0正常 1停用）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() status: string
}

// ========== SysSocialUser ==========

// 社交用户（第三方账号），等价芋道 system_social_user
@Entity({ name: 'social_user' })
@Index('idx_type_openid', ['clientType', 'openid'])
export class SysSocialUser extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'client_type', comment: '平台类型', length: 32 }) @IsString() clientType: string
  @Column({ name: 'openid', comment: '第三方标识', length: 256 }) @IsString() openid: string
  @Column({ name: 'nickname', comment: '昵称', length: 128, default: '' }) nickname: string
  @Column({ name: 'avatar', comment: '头像', length: 512, default: '' }) avatar: string
  @Column({ name: 'raw_info', comment: '原始信息', type: 'text', nullable: true }) rawInfo: string
}

// ========== SysSocialUserBind ==========

// 社交账号与后台用户绑定关系，等价芋道 system_social_user_bind（程序关联）
@Entity({ name: 'social_user_bind' })
@Index('idx_user_id', ['userId'])
@Index('idx_type_social', ['clientType', 'socialUserId'])
export class SysSocialUserBind extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'user_id', comment: '后台用户编号', default: 0 }) @Type() @IsNumber() userId: number
  @Column({ name: 'client_type', comment: '平台类型', length: 32 }) @IsString() clientType: string
  @Column({ name: 'social_user_id', comment: '社交用户编号', default: 0 }) @Type() @IsNumber() socialUserId: number
}
