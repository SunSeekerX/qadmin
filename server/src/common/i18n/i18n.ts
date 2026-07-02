import { AsyncLocalStorage } from 'async_hooks'
import { Injectable, NestMiddleware } from '@nestjs/common'
import { Request, Response, NextFunction } from 'express'

import { env } from 'src/common/env'
import { catalogs, DEFAULT_LANG } from './locales'

// i18n 上下文：基于 AsyncLocalStorage 贯穿请求链路，按 Accept-Language 选语言
const storage = new AsyncLocalStorage<string>()

// 默认/兜底语言：优先 env 配置（i18nDefaultLang），回退 locales 内置 DEFAULT_LANG
const defaultLang = (): string => env.i18nDefaultLang || DEFAULT_LANG

export const getLang = (): string => storage.getStore() || defaultLang()

export const runWithLang = <T>(lang: string, fn: () => T): T => storage.run(lang, fn)

// 翻译：按当前语言查目录，缺失回退默认语言、再回退内置默认、最后回退 key 本身；支持 {name} 占位
export const t = (key: string, args?: Record<string, string | number>): string => {
  const lang = getLang()
  const text = catalogs[lang]?.[key] ?? catalogs[defaultLang()]?.[key] ?? catalogs[DEFAULT_LANG]?.[key] ?? key
  if (!args) return text
  return text.replace(/\{(\w+)\}/g, (_match, name) => (args[name] !== undefined ? String(args[name]) : `{${name}}`))
}

// 取整个语言包（前端 i18n 拉取用）
export const getCatalog = (lang: string): Record<string, string> => catalogs[lang] || catalogs[defaultLang()] || catalogs[DEFAULT_LANG]

export const supportedLangs = (): string[] => Object.keys(catalogs)

// 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认
const parseLang = (header: string): string => {
  const first = header.split(',')[0]?.trim()
  if (!first) return defaultLang()
  if (catalogs[first]) return first
  const prefix = first.split('-')[0]
  const matched = Object.keys(catalogs).find((lang) => lang.startsWith(prefix))
  return matched || defaultLang()
}

// i18n 中间件，置于所有路由前，建立语言上下文
@Injectable()
export class I18nMiddleware implements NestMiddleware {
  use(req: Request, _res: Response, next: NextFunction) {
    // 关闭协商或强制锁定：固定单语言（如只对中国大陆，设 I18N_ENABLED=false 全程走中文）
    if (!env.i18nEnabled || env.i18nForceLang) {
      runWithLang(env.i18nForceLang || defaultLang(), () => next())
      return
    }
    const raw = (req.headers['accept-language'] as string) || ''
    runWithLang(parseLang(raw), () => next())
  }
}
