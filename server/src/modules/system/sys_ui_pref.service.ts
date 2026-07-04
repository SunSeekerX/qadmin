/*
https://docs.nestjs.com/providers#services
*/
import { Injectable, Logger } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository } from 'typeorm'

import { SysUiPref } from './system.entities'

// 解析 config 表里的分页挡位 JSON 数组（pagination_page_sizes_admin）
// DB 配置值是系统边界：解析失败/格式非法返回 null，由前端用默认挡位兜底
export const parsePageSizes = (configValue: string): number[] | null => {
  try {
    const parsed = JSON.parse(configValue)
    if (Array.isArray(parsed) && parsed.length > 0 && parsed.every((item) => Number.isInteger(item) && item > 0)) return parsed
    return null
  } catch (e) {
    uiPrefLog.warn(e instanceof Error ? (e.stack || e.message) : String(e))
    return null
  }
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
  async getPagination(userId: number): Promise<Record<string, number>> {
    const row = await this.uiPrefRepository.findOneBy({ userId })
    if (!row || !row.pagination) return {}
    try {
      return JSON.parse(row.pagination)
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      return {}
    }
  }

  /* 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射，同一用户并发改偏好可忽略） */
  async setPagination(userId: number, key: string, size: number) {
    const row = await this.uiPrefRepository.findOneBy({ userId })
    if (!row) {
      await this.uiPrefRepository.save(this.uiPrefRepository.create({ userId, pagination: JSON.stringify({ [key]: size }), createTime: new Date(), updateTime: new Date() }))
      return
    }
    let map: Record<string, number>
    try {
      map = JSON.parse(row.pagination || '{}')
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      map = {}
    }
    map[key] = size
    await this.uiPrefRepository.update({ id: row.id }, { pagination: JSON.stringify(map), updateTime: new Date() })
  }
}
