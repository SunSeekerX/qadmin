import { Injectable, ExecutionContext } from '@nestjs/common'
import { ThrottlerGuard } from '@nestjs/throttler'

import { AdminKeys, ObservabilityKeys } from 'src/modules/sys_redis_keys'

@Injectable()
export class RedisThrottlerGuard extends ThrottlerGuard {
  protected async getTracker(req: Record<string, any>): Promise<string> {
    return req.ip
  }

  protected generateKey(context: ExecutionContext, suffix: string, name: string): string {
    const request = context.switchToHttp().getRequest()
    if (String(request.route?.path ?? '').endsWith('/monitor/errors/client-events')) return ObservabilityKeys.clientThrottle(suffix)
    void name
    return AdminKeys.throttle(suffix)
  }
}
