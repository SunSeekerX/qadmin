import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable, Logger } from '@nestjs/common'
import { ModuleRef } from '@nestjs/core'
// TokenExpiredError/JsonWebTokenError 从 @nestjs/jwt 取（它已 re-export jsonwebtoken 的这两个类），
// 不直接 import 'jsonwebtoken'：后者只是传递依赖、未列进 package.json
import { JwtService, TokenExpiredError, JsonWebTokenError } from '@nestjs/jwt'
import * as crypto from 'crypto'
import { Request } from 'express'
import * as svgCaptcha from 'svg-captcha'

import { env } from 'src/common/env'
import * as tenantContext from 'src/common/tenant_context'
import * as redisKeys from 'src/modules/sys_redis_keys'
import { bizError } from 'src/common/i18n/error_code'
import { SharedService } from 'src/shared/shared.service'
import { AuthService } from '../system/sys_auth.service'
import { TenantService } from '../system/sys_tenant.service'
import { MenuService } from '../system/sys_menu.service'
import { SysUser } from '../system/system.entities'
import { UserService } from '../system/sys_user.service'
import { ResInfo } from './login.dto'
import { LogService } from '../monitor/mon_log.service'
import { Payload } from './login.interface'

@Injectable()
export class LoginService {
  // this.logger 原先在两处 catch 里被调用但从未定义 —— 那两条 warn 一旦触发就是
  // TypeError: Cannot read properties of undefined，把「记一条日志」变成新的崩溃点
  private readonly logger = new Logger(LoginService.name)

  constructor(
    private readonly sharedService: SharedService,
    @InjectRedis() private readonly redis: Redis,
    private readonly jwtService: JwtService,
    private readonly userService: UserService,
    private readonly menuService: MenuService,
    private readonly logService: LogService,
    private readonly authService: AuthService,
    private readonly moduleRef: ModuleRef,
  ) {}

  /* 创建验证码图片 */
  async createImageCaptcha(request: Request, force = false) {
    // 登录场景仅在同 IP 失败达阈值后才需要验证码；force=true 的场景（如租户自助注册）强制下发，防滥用
    const ip = this.sharedService.getReqIP(request)
    const captchaEnabled = force || (await this.authService.checkCaptchaRequired(ip))
    if (!captchaEnabled) return { captchaEnabled: false }
    const { data, text } = svgCaptcha.createMathExpr({
      // size: 4, //验证码长度
      // ignoreChars: '0o1i', // 验证码字符中排除 0o1i
      noise: 3, // 干扰线条的数量
      color: true, // 验证码的字符是否有颜色，默认没有，如果设定了背景，则默认有
      // background: '#cc9966', // 验证码图片背景颜色
      width: 115.5,
      height: 38,
    })
    const result = {
      captchaEnabled: true,
      img: data.toString(),
      uuid: this.sharedService.generateUUID(),
    }
    await this.redis.set(redisKeys.CaptchaKeys.img(result.uuid), text, 'EX', redisKeys.SysRedisKeyTTL.CAPTCHA)
    return result
  }

  /* 是否需要验证码（同 IP 登录失败达阈值才需要），登录页据此决定是否显示，与 createImageCaptcha 阈值一致 */
  async checkCaptchaRequired(request: Request) {
    const ip = this.sharedService.getReqIP(request)
    return { captchaRequired: await this.authService.checkCaptchaRequired(ip) }
  }

  /* 登录 */
  async login(request: Request) {
    const userId = (request as any).user.userId
    return this.issueToken(request, userId)
  }

  /* 社交登录发放令牌：租户号取自被绑定用户的真实归属，不信任客户端 tenant-id；并校验租户有效 */
  async issueTokenForSocial(request: Request, userId: number) {
    if (!tenantContext.isEnabled()) return this.issueToken(request, userId)
    // 按 userId 全局查（忽略当前请求租户过滤）取用户真实租户与状态
    const authRow = await tenantContext.runIgnore(() => this.userService.findAuthRow(userId))
    if (!authRow || authRow.delFlag !== '0') throw bizError('USER_NOT_EXIST')
    if (authRow.status !== '0') throw bizError('USER_DISABLED')
    // 校验租户存在/未停用/未过期（与账号密码登录的 LocalStrategy 一致）
    const tenantService = this.moduleRef.get(TenantService, { strict: false })
    await tenantService.validTenant(authRow.tenantId)
    // 在用户真实租户上下文内签发，保证 JWT 的 tenantId 与 DB 一致，下一跳 validateToken 不判死
    return tenantContext.runWithTenant(authRow.tenantId, () => this.issueToken(request, userId))
  }

  /* 发放登录令牌（账号密码登录与社交登录共用） */
  async issueToken(request: Request, userId: number) {
    const ip = this.sharedService.getReqIP(request)

    // 登录成功，清除失败次数
    await this.authService.resetLoginAttempts(ip)

    const sessionId = crypto.randomUUID().replace(/-/g, '').slice(0, 12)

    // 租户号取自请求上下文（LocalStrategy 已强制校验存在），落进 JWT 供后续越权校验
    const tenantId = tenantContext.getRequiredTenantId()

    // 原子化版本号：SET NX + GET，保证首次写入 1，后续读取不覆盖
    const versionKey = redisKeys.AdminKeys.version(userId)
    const currentVersion = parseInt(
      await this.redis.eval(
        "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])",
        1, versionKey, '1',
      ) as string,
    )

    const idle = redisKeys.SysRedisKeyTTL.ADMIN_TOKEN
    const payload: Payload = { userId, pv: currentVersion, sid: sessionId, tenantId, sat: Math.floor(Date.now() / 1000), idle }
    const jwtSign = this.jwtService.sign(payload)
    const userInfo = await this.userService.findById(userId)
    const multi = userInfo?.allowMultiSession || env.isDemoEnv
    if (!multi) await redisKeys.clearUserOnlineSessions(this.redis, userId)
    const tokenKey = multi ? redisKeys.AdminKeys.sessionToken(userId, sessionId) : redisKeys.AdminKeys.token(userId)
    await this.redis.set(tokenKey, jwtSign, 'EX', idle)

    // token 存储完成后再加载权限缓存
    await this.getInfo(userId)

    // 调用存储在线用户接口（传 sessionId 和 jwtToken）
    await this.logService.addLogininfor(request, '登录成功', redisKeys.AdminKeys.token(userId), sessionId, jwtSign)
    return { token: jwtSign }
  }

  /* 退出登录 */
  async logout(token: string) {
    try {
      const payload = this.jwtService.verify(token)
      await redisKeys.revokeAdminSession(this.redis, payload.userId, payload.sid, token)
    } catch (error) {
      // [人工决策-2026-08-06 22:30:09] token 过期/非法时点「退出登录」是正常用户路径，不是错误：
      // 前端 token 过期后仍会调一次 logout，这里 jwtService.verify 必抛 TokenExpiredError。
      // 原先统一 warn + 完整堆栈，生产每天刷一堆无意义堆栈（jsonwebtoken/verify.js:190 恒为栈顶），
      // 真实错误反被淹没（见全局规则「告警必须自带聚合上限」的同源动机）。
      // 该场景无需补偿：这类 token 对应的 Redis 项靠 TTL 自然过期（ADMIN_TOKEN/ADMIN_ONLINE 与 token 生命周期对齐）。
      // 其余意外错误（Redis 不可用等）仍按全局规则打完整堆栈。
      if (error instanceof TokenExpiredError || error instanceof JsonWebTokenError) {
        this.logger.debug(`logout 时 token 已失效(正常路径): ${error.message}`)
        return
      }
      this.logger.warn(error instanceof Error ? (error.stack || error.message) : String(error))
    }
  }

  /* 获取用户信息 */
  async getInfo(userId: number): Promise<ResInfo> {
    // 用户自身资料按 userId（全局唯一）读取，忽略租户过滤：保证超管访问其他租户时仍能加载本人信息与权限
    const user: SysUser = await tenantContext.runIgnore(() => this.userService.findOneUserAllById(userId))
    if (!user) throw bizError('USER_INFO_CHANGED')
    const hasDept = !!(user.dept && Number(user.dept.deptId) > 0)
    const deptId = hasDept ? String(user.dept.deptId) : ''
    const deptName = hasDept ? (user.dept.deptName ?? '') : ''
    const roleKeyArr: string[] = user.roles.map((role) => role.roleKey)
    let permissions = []
    if (!roleKeyArr.length) {
      permissions = []
    } else {
      if (roleKeyArr.find((roleKey) => roleKey == 'admin')) {
        permissions = ['*:*:*']
      } else {
        const roleIdArr = user.roles.map((role) => role.roleId)
        permissions = await this.menuService.getAllPermissionsByRoles(roleIdArr)
      }
    }
    /* 将用户信息、权限数组、角色数组 存放进入缓存（pipeline 1 RTT + TTL 对齐 token）；无部门时显式清理 dept_id/dept_name 键，对齐 Go/Rust 跨栈契约 */
    const keys = [
      redisKeys.AdminKeys.name(userId),
      redisKeys.AdminKeys.nickName(userId),
      redisKeys.AdminKeys.permissions(userId),
      redisKeys.AdminKeys.roleKeys(userId),
      redisKeys.AdminKeys.roles(userId),
    ]
    const values: Array<string | number> = [
      user.userName,
      user.nickName,
      JSON.stringify(permissions),
      JSON.stringify(roleKeyArr),
      JSON.stringify(user.roles),
    ]
    if (hasDept) {
      keys.push(redisKeys.AdminKeys.deptId(userId), redisKeys.AdminKeys.deptName(userId))
      values.push(deptId, deptName)
    }
    await this.redis.eval(
      redisKeys.setAdminCacheLua,
      keys.length,
      ...keys,
      redisKeys.SysRedisKeyTTL.ADMIN_TOKEN,
      ...values,
    )
    if (!hasDept) {
      await this.redis.del(redisKeys.AdminKeys.deptId(userId), redisKeys.AdminKeys.deptName(userId))
    }
    return {
      permissions,
      roles: roleKeyArr,
      user,
    }
  }

  /* 获取当前用户的菜单 */
  async getRouterByUser(userId: number) {
    // 同 getInfo：按 userId 忽略租户读取本人，避免超管访问其他租户时路由加载失败
    const user: SysUser = await tenantContext.runIgnore(() => this.userService.findOneUserAllById(userId))
    const isAdmin = user.roles.some((role) => role.roleKey === 'admin')
    const roleIdArr = user.roles.map((role) => role.roleId)
    if (!isAdmin && !roleIdArr.length) return []
    return await this.menuService.getMenuList(isAdmin, roleIdArr)
  }
}
