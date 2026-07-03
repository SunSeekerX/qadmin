import bcrypt from 'bcryptjs'
import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'

import { AdminKeys, CaptchaKeys, SysRedisKeyTTL } from 'src/modules/sys_redis_keys'
import { bizError } from 'src/common/i18n/error_code'
import { SharedService } from 'src/shared/shared.service'
import { UserService } from './sys_user.service'

@Injectable()
export class AuthService {
  constructor(
    @InjectRedis() private readonly redis: Redis,
    private readonly sharedService: SharedService,
    private readonly userService: UserService,
  ) {}

  /* 判断验证码是否正确 */
  async checkImgCaptcha(uuid: string, code: string) {
    const result = await this.redis.get(CaptchaKeys.img(uuid))
    if (!result || code.toLowerCase() !== result.toLowerCase()) {
      throw bizError('CAPTCHA_ERROR')
    }
    await this.redis.del(CaptchaKeys.img(uuid))
  }

  /* 检查是否需要验证码（失败次数 >= 3 时强制验证码）。登录失败限流属认证域，放本服务避免 auth↔login 模块循环依赖 */
  async checkCaptchaRequired(ip: string): Promise<boolean> {
    const attempts = await this.redis.get(AdminKeys.loginAttempts(ip))
    return parseInt(attempts || '0', 10) >= 3
  }

  /* 记录登录失败次数 */
  async incrementLoginAttempts(ip: string) {
    const key = AdminKeys.loginAttempts(ip)
    await this.redis.incr(key)
    await this.redis.expire(key, SysRedisKeyTTL.LOGIN_ATTEMPTS)
  }

  /* 清除登录失败次数 */
  async resetLoginAttempts(ip: string) {
    await this.redis.del(AdminKeys.loginAttempts(ip))
  }

  /* 判断用户账号密码是否正确 */
  async validateUser(username: string, password: string) {
    const user = await this.userService.findOneByUsername(username)
    if (!user) throw bizError('USER_PASSWORD_ERROR')
    if (!(await bcrypt.compare(password, user.password))) throw bizError('USER_PASSWORD_ERROR')
    return user
  }

  /* 判断token 是否过期 或者被重置（兼容单会话 + 多会话）；并以 DB 真实租户号重新绑定，防伪造/旧令牌 */
  async validateToken(userId: number, pv: number, restoken: string, tokenTenantId: number) {
    // 先查单会话 key
    const singleToken = await this.redis.get(AdminKeys.token(userId))
    if (singleToken === restoken) {
      // 单会话命中，继续检查密码版本
    } else {
      // 再查多会话 Set
      const isInSet = await this.redis.sismember(AdminKeys.tokens(userId), restoken)
      if (!isInSet) throw bizError('SESSION_EXPIRED')
    }
    const passwordVersion = parseInt(await this.redis.get(AdminKeys.version(userId)))
    if (pv !== passwordVersion) throw bizError('USER_INFO_CHANGED')
    // 回源校验用户鉴权行：
    // 1. 用户存在、未删除、未停用（防被禁用/删除用户的旧 token 继续访问）
    // 2. JWT 里的租户号与真实租户一致（防漏洞期 tenantId=0 旧令牌、用户迁移租户后的旧令牌）
    const authRow = await this.userService.findAuthRow(userId)
    if (!authRow || authRow.delFlag !== '0') throw bizError('USER_NOT_EXIST')
    if (authRow.status !== '0') throw bizError('USER_DISABLED')
    if (authRow.tenantId !== tokenTenantId) throw bizError('TENANT_CHANGED')
    return authRow.tenantId
  }
}
