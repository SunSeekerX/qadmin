import type Redis from 'ioredis'

import { env } from '@/lib/env'
import type { AuthType } from '@/lib/types'
import { HttpClient } from './http_client'
import { getRedis } from './redis'

export interface AuthTokens {
  admin: string
}

// 清登录失败计数，避免触发验证码（qadmin redis key：qadmin:admin:login_attempts:<ip>）
// 后端在 Docker 容器内时，它看到的 client IP 是 Docker 网关(如 172.18.0.1)而非 127.0.0.1，
// 故不能只枚举固定 IP——用 SCAN 把 login_attempts:* 全清，与后端实际看到的 IP 无关。
const clearLoginAttempts = async (redis: Redis) => {
  try {
    let cursor = '0'
    do {
      const [next, keys] = await redis.scan(cursor, 'MATCH', 'qadmin:admin:login_attempts:*', 'COUNT', 100)
      cursor = next
      if (keys.length) await redis.del(...keys)
    } while (cursor !== '0')
  } catch {}
}

export const loginAsAdmin = async (client: HttpClient, redis?: Redis): Promise<string> => {
  return loginAs(client, env.ADMIN_USERNAME, env.ADMIN_PASSWORD, redis)
}

// 通用登录：任意账号（强退测试要用测试用户单独登录造会话）
export const loginAs = async (client: HttpClient, username: string, password: string, redis?: Redis): Promise<string> => {
  const r = redis || getRedis()
  await r.connect().catch(() => {})
  await clearLoginAttempts(r)

  const res = await client.post('/login', { username, password, code: '', uuid: '' })

  if (res.data?.code !== 200) {
    throw new Error(`登录失败(${username}@${env.BASE_URL}): ${JSON.stringify(res.data)}`)
  }
  const token = res.data.token || res.data.data?.token
  if (!token) throw new Error(`登录响应无 token: ${JSON.stringify(res.data)}`)
  return token
}

export const initAuth = async (client: HttpClient): Promise<AuthTokens> => {
  const redis = getRedis()
  await redis.connect().catch(() => {})
  return { admin: await loginAsAdmin(client, redis) }
}

export const getTokenForAuth = (tokens: AuthTokens, auth: AuthType): string | undefined => {
  return auth === 'admin' ? tokens.admin : undefined
}
