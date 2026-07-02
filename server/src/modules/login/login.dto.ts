import { ApiProperty } from '@nestjs/swagger'
import { Type } from 'class-transformer'
import { IsString, IsOptional, IsNumber } from 'class-validator'

import { SysUser } from 'src/modules/system/system.entities'

export class ReqLoginDto {
  @ApiProperty({ description: '唯一标识', required: false }) @IsOptional() @IsString() uuid?: string
  @ApiProperty({ description: '验证码', required: false }) @IsOptional() @IsString() code?: string
  @ApiProperty({ description: '用户名' }) @IsString() username: string
  @ApiProperty({ description: '密码' }) @IsString() password: string
  @ApiProperty({ description: '租户编号', required: false }) @IsOptional() @Type() @IsNumber() tenantId?: number
}

export class ResImageCaptchaDto {
  @ApiProperty({ description: '是否需要验证码（同 IP 登录失败达阈值才需要）' }) captchaEnabled: boolean
  @ApiProperty({ description: 'base64图片编码', required: false }) img?: string
  @ApiProperty({ description: 'uuid码', required: false }) uuid?: string
}

export class ResLoginDto {
  @ApiProperty({ description: 'token密匙' }) token: string
}

export class ResInfo {
  @ApiProperty({ description: '权限标识' }) permissions: string[]
  @ApiProperty({ description: '角色标识' }) roles: string[]
  @ApiProperty({ description: '用户信息' }) user: SysUser
}
