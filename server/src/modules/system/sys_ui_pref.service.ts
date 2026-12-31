/*
https://docs.nestjs.com/providers#services
*/
import { Injectable, Logger } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository } from 'typeorm'

import { DEFAULT_PAGE_SIZES, MAX_PAGE_SIZE, MIN_PAGE_SIZE } from 'src/common/pipes'
import { SysConfig, SysUiPref, SysUser } from './system.entities'

// 解析 config 表里的分页挡位 JSON 数组（pagination_page_sizes_admin）
// DB 配置值是系统边界：解析失败/格式非法/超出约定上限返回 null，由前端用默认挡位兜底
export const parsePageSizes = (configValue: string): number[] | null => {
  try {
    const parsed = JSON.parse(configValue)
    if (
      Array.isArray(parsed) &&
      parsed.length > 0 &&
      parsed.every((item) => Number.isInteger(item) && item >= MIN_PAGE_SIZE && item <= MAX_PAGE_SIZE)
    ) {
      return parsed
    }
    return null
  } catch (e) {
    uiPrefLog.warn(e instanceof Error ? (e.stack || e.message) : String(e))
    return null
  }
}

// 按支持挡位归一化单个分页偏好值：非法值返回 null，超范围显式纠正为合法挡位
export const normalizePaginationSize = (size: number, allowedSizes?: number[] | null): number | null => {
  if (!Number.isInteger(size) || size < MIN_PAGE_SIZE) return null
  const source = allowedSizes?.length ? allowedSizes : [...DEFAULT_PAGE_SIZES]
  const tiers = Array.from(new Set(source.filter((item) => Number.isInteger(item) && item >= MIN_PAGE_SIZE && item <= MAX_PAGE_SIZE))).sort(
    (a, b) => a - b,
  )
  const effective = tiers.length ? tiers : [...DEFAULT_PAGE_SIZES]
  if (effective.includes(size)) return size
  const upper = effective[effective.length - 1]
  if (size > upper) return upper
  for (let i = effective.length - 1; i >= 0; i--) {
    if (effective[i] <= size) return effective[i]
  }
  return effective[0]
}

// 归一化分页偏好映射，过滤非法值并显式纠正超出支持范围的偏好
export const normalizePaginationMap = (
  prefMap: Record<string, unknown> | null | undefined,
  allowedSizes?: number[] | null,
): Record<string, number> => {
  if (!prefMap || typeof prefMap !== 'object') return {}
  const normalized: Record<string, number> = {}
  for (const [key, value] of Object.entries(prefMap)) {
    const valid = normalizePaginationSize(Number(value), allowedSizes)
    if (valid !== null) normalized[key] = valid
  }
  return normalized
}

const uiPrefLog = new Logger('SysUiPrefService')

@Injectable()
export class SysUiPrefService {
  private readonly logger = uiPrefLog

  constructor(
    @InjectRepository(SysUiPref)
    private readonly uiPrefRepository: Repository<SysUiPref>,
  ) {}

  /* 读取用户分页偏好映射 {位置key: pageSize} */
  async getPagination(userId: number) {
    return this.changePagination(userId)
  }

  async setPagination(userId: number, key: string, size: number) {
    await this.changePagination(userId, { key, size })
  }

  private async changePagination(userId: number, change?: { key: string; size: number }) {
    return this.uiPrefRepository.manager.transaction(async (manager) => {
      // 首次保存没有可锁的偏好行，三端先锁用户，再读取偏好。
      if (change) {
        await manager.getRepository(SysUser).findOneOrFail({
          select: { userId: true }, where: { userId }, lock: { mode: 'pessimistic_write' },
        })
      }
      const repo = manager.getRepository(SysUiPref)
      const row = await repo.findOne({ where: { userId }, lock: { mode: 'pessimistic_write' } })
      let values: Record<string, number> = {}
      if (row?.pagination) {
        try {
          const parsed = JSON.parse(row.pagination)
          if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) values = parsed
        } catch (e) {
          this.logger.warn(e instanceof Error ? e.message : String(e))
        }
      }
      // GET 会纠正并写回，拿到行锁后再查当前配置，避免过期缓存改写新偏好。
      const config = change ? null : await manager.getRepository(SysConfig).findOneBy({ configKey: 'pagination_page_sizes_admin' })
      const pageSizes = config ? parsePageSizes(config.configValue) : null
      const next = change ? { ...values, [change.key]: change.size } : normalizePaginationMap(values, pageSizes)
      const pagination = JSON.stringify(next)
      if (pagination !== JSON.stringify(values)) {
        const now = new Date()
        if (row) await repo.update({ id: row.id }, { pagination, updateTime: now })
        else await repo.insert({ userId, pagination, createTime: now, updateTime: now })
      }
      return { pageSizes, pagination: next }
    })
  }
}
