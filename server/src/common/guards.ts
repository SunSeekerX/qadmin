import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable, Inject, CanActivate, ExecutionContext, Logger } from '@nestjs/common'
import { Reflector } from '@nestjs/core'
import { AuthGuard } from '@nestjs/passport'
import { Observable } from 'rxjs'
import { Request } from 'express'

import { AUDIT_LOG_SINK, type AuditLogSink } from './audit_log_sink'
import { AdminKeys } from './sys_redis_keys'
import { env } from 'src/common/env'
import * as constants from './constants'
import { ApiException, LogicalEnum } from './types'
import { PermissionObj, RoleObj, RepeatSubmitOption } from './decorators'

// ========== JwtAuthGuard ==========

@Injectable()
export class JwtAuthGuard extends AuthGuard('jwt') {
  constructor(private reflector: Reflector) {
    super()
  }
  canActivate(context: ExecutionContext): boolean | Promise<boolean> | Observable<boolean> {
    // getHandler 值将覆盖 getClass上面的值
    const noInterception = this.reflector.getAllAndOverride(constants.PUBLIC_KEY, [context.getHandler(), context.getClass()])
    if (noInterception) return true
    return super.canActivate(context)
  }

  /* 主动处理错误 */
  handleRequest(err, user, info) {
    if (err || !user) {
      throw err || new ApiException('登录状态已过期', 401)
    }
    return user
  }
}

// ========== LocalAuthGuard ==========

@Injectable()
export class LocalAuthGuard extends AuthGuard('local') {
  private readonly logger = new Logger(LocalAuthGuard.name)

  constructor(@Inject(AUDIT_LOG_SINK) private readonly logService: AuditLogSink) {
    super()
  }

  handleRequest(err: any, user: any, _info: any, context: ExecutionContext) {
    if (err || !user) {
      const request = context.switchToHttp().getRequest()
      request.user = user
      const rawMsg = err?.response ?? (err instanceof Error ? err.message : err)
      const msg = typeof rawMsg === 'string' && rawMsg ? rawMsg : '登录失败'
      this.logService.addLogininfor(request, msg).catch((e) => {
        this.logger.warn(`记录登录失败日志异常: ${e instanceof Error ? e.message : String(e)}`)
      })
      throw err || new ApiException(msg)
    }
    return user
  }
}

// ========== RolePermissionAuthGuard（合并角色+权限校验，1 次 Redis pipeline 代替 2 次独立 GET）==========

@Injectable()
export class RolePermissionAuthGuard implements CanActivate {
  constructor(private reflector: Reflector, @InjectRedis() private readonly redis: Redis) {}
  async canActivate(context: ExecutionContext) {
    const isPublic = this.reflector.getAllAndOverride<boolean>(constants.PUBLIC_KEY, [context.getHandler(), context.getClass()])
    if (isPublic) return true

    const roleObj = this.reflector.getAllAndOverride<RoleObj>(constants.ROLES_KEY_METADATA, [context.getHandler(), context.getClass()])
    const permissionObj = this.reflector.getAllAndOverride<PermissionObj>(constants.PERMISSION_KEY_METADATA, [context.getHandler(), context.getClass()])

    const needRole = roleObj && roleObj.roleArr.length > 0
    const needPermission = permissionObj && permissionObj.permissionArr.length > 0
    if (!needRole && !needPermission) return true

    const request = context.switchToHttp().getRequest()
    const userId = request.user?.userId

    // pipeline 批量取 Redis（1 次 RTT）
    let roleSet: Set<string> | null = null
    let permissionSet: Set<string> | null = null

    // 角色校验需同时看 *:*:* 超权(god-mode 对角色/权限校验口径一致)，故 needRole 时两者都取；纯权限校验仍 1 GET 保持热路径
    if (needRole) {
      const pipeline = this.redis.pipeline()
      pipeline.get(AdminKeys.roleKeys(userId))
      pipeline.get(AdminKeys.permissions(userId))
      const results = await pipeline.exec()
      roleSet = results[0][1] ? new Set(JSON.parse(results[0][1] as string)) : null
      permissionSet = results[1][1] ? new Set(JSON.parse(results[1][1] as string)) : null
      // 两者皆无才算会话过期；只要其一在即可判定 god-mode（*:*:* 账号即便 roleKeys 缓存被逐出也不误判 401）
      if (!roleSet && !permissionSet) throw new ApiException('登录状态已过期', 401)
    } else {
      const raw = await this.redis.get(AdminKeys.permissions(userId))
      if (raw === null) throw new ApiException('登录状态已过期', 401)
      permissionSet = new Set(JSON.parse(raw))
    }

    // god-mode：admin 角色或 *:*:* 任一即放行（两者本应等价，统一口径避免角色校验漏认 *:*:*）
    const isSuper = !!roleSet?.has('admin') || !!permissionSet?.has('*:*:*')

    // 角色校验
    if (needRole && !isSuper) {
      if (!roleSet) throw new ApiException('登录状态已过期', 401)
      const check = roleObj.logical === LogicalEnum.or
        ? roleObj.roleArr.some((r) => roleSet.has(r))
        : roleObj.roleArr.every((r) => roleSet.has(r))
      if (!check) throw new ApiException('暂无权限访问，请联系管理员')
    }

    // 权限校验
    if (needPermission && !isSuper) {
      if (!permissionSet) throw new ApiException('登录状态已过期', 401)
      const check = permissionObj.logical === LogicalEnum.or
        ? permissionObj.permissionArr.some((p) => permissionSet.has(p))
        : permissionObj.permissionArr.every((p) => permissionSet.has(p))
      if (!check) throw new ApiException('暂无权限访问，请联系管理员')
    }

    return true
  }
}

// ========== RepeatSubmitGuard ==========

@Injectable()
export class RepeatSubmitGuard implements CanActivate {
  constructor(private readonly reflector: Reflector, @InjectRedis() private readonly redis: Redis) {}
  async canActivate(context: ExecutionContext): Promise<boolean> {
    const repeatSubmitOption: RepeatSubmitOption = this.reflector.get(constants.REOEATSUBMIT_METADATA, context.getHandler())
    if (!repeatSubmitOption) return true
    const request: Request = context.switchToHttp().getRequest()
    const userId = (request as any).user?.userId ?? 'anon'
    const repeatKey = AdminKeys.repeatSubmit(`${userId}:${request.method}:${request.url}`)
    const data = {
      body: request.body,
      prams: request.params,
      query: request.query,
    }
    const dataString = JSON.stringify(data)
    // 原子写入：只有第一个请求能成功 SET
    const locked = await this.redis.set(repeatKey, dataString, 'EX', repeatSubmitOption.interval, 'NX')
    if (locked) return true
    // key 已存在，比对内容：相同请求体拦截，不同放行
    const cache = await this.redis.get(repeatKey)
    if (cache === dataString) throw new ApiException(repeatSubmitOption.message)
    return true
  }
}

// ========== DemoEnvironmentGuard ==========

@Injectable()
export class DemoEnvironmentGuard implements CanActivate {
  constructor() {}
  async canActivate(context: ExecutionContext): Promise<boolean> {
    const isDemoEnvironment = env.isDemoEnv
    if (!isDemoEnvironment) return true
    const request: Request = context.switchToHttp().getRequest()
    if (request.method === 'POST' && request.path === `${env.apiGlobalPrefix}/session/heartbeat`) return true
    const allowUrlArr = [`${env.apiGlobalPrefix}/login`, `${env.apiGlobalPrefix}/logout`] //放过的路由
    if (request.method.toLocaleLowerCase() != 'get' && !allowUrlArr.includes(request.url))
      throw new ApiException('演示环境,不允许操作')
    return true
  }
}
