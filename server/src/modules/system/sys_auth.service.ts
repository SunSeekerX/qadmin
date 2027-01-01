import bcrypt from 'bcryptjs'
import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { ModuleRef } from '@nestjs/core'
import { JwtService } from '@nestjs/jwt'

import type { Payload } from '../login/login.interface'
import { adminCacheKeys, AdminKeys, CaptchaKeys, SysRedisKeyTTL } from 'src/modules/sys_redis_keys'
import { env } from 'src/common/env'
import { bizError } from 'src/common/i18n/error_code'
import { SharedService } from 'src/shared/shared.service'
import { UserService } from './sys_user.service'
import type { TenantService } from './sys_tenant.service'

// 检查固定凭据与密码版本后才续期。未到刷新步长只读取，不重写在线及权限缓存。
const touchSessionLua = `
  local key = KEYS[1]
  if redis.call('GET', key) ~= ARGV[1] then
    key = KEYS[2]
    if redis.call('GET', key) ~= ARGV[1] then return -2 end
  end
  if redis.call('GET', KEYS[3]) ~= ARGV[2] then return -3 end
  local ttl = redis.call('TTL', key)
  local idle = tonumber(ARGV[3])
  local target = math.min(idle, tonumber(ARGV[4]))
  local step = idle <= 60 and math.max(1, math.floor(idle/4)) or math.min(3600, math.max(30, math.floor(idle/24)))
  if ttl > 0 and ttl < target and ttl <= idle - step then
    redis.call('EXPIRE', key, target)
    redis.call('EXPIRE', KEYS[4], target)
    for i = 5, #KEYS do
      local cur = redis.call('TTL', KEYS[i])
      if cur > 0 and cur < target then redis.call('EXPIRE', KEYS[i], target) end
    end
    ttl = target
  end
  return ttl
`

@Injectable()
export class AuthService {
  private tenantService: TenantService | null = null

  constructor(
    @InjectRedis() private readonly redis: Redis,
    private readonly sharedService: SharedService,
    private readonly userService: UserService,
    private readonly jwtService: JwtService,
    private readonly moduleRef: ModuleRef,
  ) {}

  /* 同步验证 JWT 签名并返回 Payload */
  verifyToken(token: string): Payload {
    return this.jwtService.verify<Payload>(token)
  }

  /* 非 HTTP Guard 通道（WS / SSE）统一鉴权：验签 + 租户有效性 + 会话/密码版本校验 */
  async verifyAndValidateSession(token: string): Promise<Payload> {
    const payload = this.verifyToken(token)
    if (env.tenantEnable) {
      if (!this.tenantService) {
        const { TenantService } = await import('./sys_tenant.service')
        this.tenantService = this.moduleRef.get(TenantService, { strict: false })
      }
      await this.tenantService.validTenant(payload.tenantId)
    }
    await this.validateToken(payload, token)
    return payload
  }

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
  async validateToken(payload: Payload, token: string) {
    const { userId, pv, tenantId, sid, idle, exp } = payload
    // 回源校验用户鉴权行：
    // 1. 用户存在、未删除、未停用（防被禁用/删除用户的旧 token 继续访问）
    // 2. JWT 里的租户号与真实租户一致（防漏洞期 tenantId=0 旧令牌、用户迁移租户后的旧令牌）
    const authRow = await this.userService.findAuthRow(userId)
    if (!authRow || authRow.delFlag !== '0') throw bizError('USER_NOT_EXIST')
    if (authRow.status !== '0') throw bizError('USER_DISABLED')
    if (authRow.tenantId !== tenantId) throw bizError('TENANT_CHANGED')

    const maxExpireAt = exp * 1000
    let idleExpireAt = maxExpireAt
    if (idle > 0) {
      if (!sid || !exp) throw bizError('SESSION_EXPIRED')
      const keys = [
        AdminKeys.token(userId), AdminKeys.sessionToken(userId, sid), AdminKeys.version(userId),
        AdminKeys.onlineSession(userId, sid), ...adminCacheKeys(userId),
      ]
      const ttl = Number(await this.redis.eval(touchSessionLua, keys.length, ...keys, token, pv, idle, exp - Math.floor(Date.now() / 1000)))
      if (ttl === -3) throw bizError('USER_INFO_CHANGED')
      if (ttl < 0) throw bizError('SESSION_EXPIRED')
      idleExpireAt = Math.min(maxExpireAt, Date.now() + ttl * 1000)
    } else {
      // 升级前的凭据保持原寿命，不将新凭据回退到旧集合。
      const [single, version] = await this.redis.mget(AdminKeys.token(userId), AdminKeys.version(userId))
      const key = single === token ? AdminKeys.token(userId) : AdminKeys.tokens(userId)
      if (single !== token && !(await this.redis.sismember(key, token))) throw bizError('SESSION_EXPIRED')
      if (version !== String(pv)) throw bizError('USER_INFO_CHANGED')
      const ttl = await this.redis.ttl(key)
      if (ttl === -2) throw bizError('SESSION_EXPIRED')
      if (ttl >= 0) idleExpireAt = Math.min(maxExpireAt, Date.now() + ttl * 1000)
    }
    return { userId, tenantId: authRow.tenantId, session: { idleExpireAt, maxExpireAt } }
  }
}
