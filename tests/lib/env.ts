import { resolve } from 'path'
import { readFileSync } from 'fs'
import { parse } from 'dotenv'

// Vitest/Vite 会注入 process.env.BASE_URL='/'（Vite base 默认值），它会盖掉 .env 的真实 BASE_URL，
// 导致请求 URL 变成相对路径 "/api/login" → undici 报 "Invalid URL"。先清掉这个无效注入。
if (process.env.BASE_URL === '/') delete process.env.BASE_URL

// 通过 TEST_ENV_FILE 指定 env 文件（默认 .env.nestjs）
const envFile = process.env.TEST_ENV_FILE || '.env.nestjs'
try {
  const parsed = parse(readFileSync(resolve(process.cwd(), envFile)))
  for (const [key, value] of Object.entries(parsed)) {
    if (process.env[key] == null) process.env[key] = value
  }
} catch {}

export const env = {
  get BASE_URL() { return process.env.BASE_URL || 'http://localhost:3000' },
  get API_PREFIX() { return process.env.API_PREFIX ?? '/api' },
  // 多租户：登录与请求带 tenant-id 头；admin 属系统租户 0
  get TENANT_ID() { return process.env.TENANT_ID ?? '0' },
  // 当前被测后端标识：按端隔离测试数据(qa_test_<backend>_)，三端并发写不撞唯一键。优先 env，缺省从 TEST_ENV_FILE 名推断
  get BACKEND() { return process.env.BACKEND || (process.env.TEST_ENV_FILE || '').replace(/^\.env\./, '') || 'nestjs' },

  get ADMIN_USERNAME() { return process.env.ADMIN_USERNAME || 'admin' },
  get ADMIN_PASSWORD() { return process.env.ADMIN_PASSWORD || 'admin123' },

  get DB_HOST() { return process.env.DB_HOST || 'localhost' },
  get DB_PORT() { return parseInt(process.env.DB_PORT || '43306') },
  get DB_USER() { return process.env.DB_USER || 'root' },
  get DB_PASSWORD() { return process.env.DB_PASSWORD || '' },
  get DB_DATABASE() { return process.env.DB_DATABASE || 'qadmin_dev' },

  get REDIS_HOST() { return process.env.REDIS_HOST || 'localhost' },
  get REDIS_PORT() { return parseInt(process.env.REDIS_PORT || '46379') },
  get REDIS_DB() { return parseInt(process.env.REDIS_DB || '0') },
  get REDIS_PASSWORD() { return process.env.REDIS_PASSWORD || '' },

  // 多后端对比目标
  get NESTJS_URL() { return process.env.NESTJS_URL || 'http://localhost:3000' },
  get NESTJS_API_PREFIX() { return process.env.NESTJS_API_PREFIX || '/api' },
  get GO_URL() { return process.env.GO_URL || '' },
  get GO_API_PREFIX() { return process.env.GO_API_PREFIX || '/api-go' },
  get RUST_URL() { return process.env.RUST_URL || '' },
  get RUST_API_PREFIX() { return process.env.RUST_API_PREFIX || '/api-rust' },

  // 泛化对比目标：COMPARE_BACKENDS 列出参与对比的后端 id（逗号分隔），每个 id 用 <ID>_URL / <ID>_PREFIX 配置
  // (id 大写作 env key 前缀，如 py → PY_URL/PY_PREFIX)。留空则回退到 NESTJS/GO/RUST 三端老约定。
  get COMPARE_BACKENDS() { return (process.env.COMPARE_BACKENDS || '').split(',').map((s) => s.trim()).filter(Boolean) },
  backendUrl(id: string) { return process.env[`${id.toUpperCase()}_URL`] || '' },
  backendPrefix(id: string) { return process.env[`${id.toUpperCase()}_PREFIX`] || `/api-${id}` },
  // 各后端的 Redis DB 索引（隔离模式下每端独立 DB，清 login_attempts 须清对端的 DB）；缺省回退全局 REDIS_DB
  backendRedisDb(id: string) { const v = process.env[`${id.toUpperCase()}_REDIS_DB`]; return v != null && v !== '' ? parseInt(v) : this.REDIS_DB },
}
