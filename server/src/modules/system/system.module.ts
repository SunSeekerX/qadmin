import { Module } from '@nestjs/common'
import { JwtModule } from '@nestjs/jwt'
import { TypeOrmModule } from '@nestjs/typeorm'
import { PassportModule } from '@nestjs/passport'

import { env } from 'src/common/env'

import { AuthService } from './sys_auth.service'
import { UserService } from './sys_user.service'
import { RoleService } from './sys_role.service'
import { DeptService } from './sys_dept.service'
import { MenuService } from './sys_menu.service'
import { DictService } from './sys_dict.service'
import { PostService } from './sys_post.service'
import { NoticeService } from './sys_notice.service'
import { SysConfigService } from './sys_config.service'
import { SysUiPrefService } from './sys_ui_pref.service'
import { TenantService } from './sys_tenant.service'
import { TenantPackageService } from './sys_tenant_package.service'
import { SensitiveWordService } from './sys_sensitive_word.service'
import { NotifyService } from './sys_notify.service'
import { SmsService } from './sys_sms.service'
import { MailService } from './sys_mail.service'
import { SocialService } from './sys_social.service'
import { UserController } from './sys_user.controller'
import { RoleController } from './sys_role.controller'
import { DeptController } from './sys_dept.controller'
import { MenuController } from './sys_menu.controller'
import { DictController } from './sys_dict.controller'
import { PostController } from './sys_post.controller'
import { NoticeController } from './sys_notice.controller'
import { SysConfigController } from './sys_config.controller'
import { TenantController } from './sys_tenant.controller'
import { TenantPackageController } from './sys_tenant_package.controller'
import { SensitiveWordController } from './sys_sensitive_word.controller'
import { NotifyController } from './sys_notify.controller'
import { SmsController } from './sys_sms.controller'
import { MailController } from './sys_mail.controller'
import { I18nController } from './sys_i18n.controller'
import { JwtStrategy, LocalStrategy } from './sys_auth.strategy'

import {
  SysUser, SysRole, SysDept, SysMenu, SysPost, SysNotice, SysConfig, SysDictType, SysDictData, SysUiPref,
  SysTenant, SysTenantPackage, SysSensitiveWord,
  SysNotifyTemplate, SysNotifyMessage, SysSmsChannel, SysSmsTemplate, SysSmsLog,
  SysMailAccount, SysMailTemplate, SysMailLog, SysSocialClient, SysSocialUser, SysSocialUserBind,
} from './system.entities'

@Module({
  imports: [
    TypeOrmModule.forFeature([
      SysUser, SysRole, SysDept, SysMenu, SysPost, SysNotice, SysConfig, SysDictType, SysDictData, SysUiPref,
      SysTenant, SysTenantPackage, SysSensitiveWord,
      SysNotifyTemplate, SysNotifyMessage, SysSmsChannel, SysSmsTemplate, SysSmsLog,
      SysMailAccount, SysMailTemplate, SysMailLog, SysSocialClient, SysSocialUser, SysSocialUserBind,
    ]),
    PassportModule,
    JwtModule.register({ secret: env.jwtSecret }),
  ],
  controllers: [
    UserController, RoleController, DeptController, MenuController,
    DictController, PostController, NoticeController, SysConfigController,
    TenantController, TenantPackageController, SensitiveWordController,
    NotifyController, SmsController, MailController,
    I18nController,
  ],
  providers: [
    AuthService, UserService, RoleService, DeptService, MenuService,
    DictService, PostService, NoticeService, SysConfigService, SysUiPrefService,
    TenantService, TenantPackageService, SensitiveWordService,
    NotifyService, SmsService, MailService, SocialService,
    JwtStrategy, LocalStrategy,
  ],
  exports: [
    AuthService, UserService, RoleService, DeptService, MenuService,
    DictService, PostService, SysConfigService, TenantService, SocialService,
  ],
})
export class SystemModule {}
