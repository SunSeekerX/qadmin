import { Controller, Delete, Get, Param } from '@nestjs/common'
import { ApiTags } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { CacheService } from './mon_cache.service'

@ApiTags('缓存监控')
@Controller('monitor/cache')
export class CacheController {
  constructor(private readonly cacheService: CacheService) {}

  // redis 信息（缓存监控仪表盘）
  @Get()
  @decorators.RequiresPermissions('monitor:cache:list')
  getRedisInfo() {
    return this.cacheService.getRedisInfo()
  }

  // 缓存名称列表
  @Get('getNames')
  @decorators.RequiresPermissions('monitor:cache:list')
  getNames() {
    return this.cacheService.getNames()
  }

  // 指定缓存名下的键名列表
  @Get('getKeys/:cacheName')
  @decorators.RequiresPermissions('monitor:cache:list')
  getKeys(@Param('cacheName') cacheName: string) {
    return this.cacheService.getKeys(cacheName)
  }

  // 指定键的缓存内容
  @Get('getValue/:cacheName/:cacheKey')
  @decorators.RequiresPermissions('monitor:cache:list')
  getValue(@Param('cacheName') cacheName: string, @Param('cacheKey') cacheKey: string) {
    return this.cacheService.getValue(cacheName, cacheKey)
  }

  // 清理指定缓存名
  @Delete('clearCacheName/:cacheName')
  @decorators.RequiresPermissions('monitor:cache:remove')
  clearCacheName(@Param('cacheName') cacheName: string) {
    return this.cacheService.clearCacheName(cacheName)
  }

  // 清理指定键
  @Delete('clearCacheKey/:cacheKey')
  @decorators.RequiresPermissions('monitor:cache:remove')
  clearCacheKey(@Param('cacheKey') cacheKey: string) {
    return this.cacheService.clearCacheKey(cacheKey)
  }

  // 清理全部缓存
  @Delete('clearCacheAll')
  @decorators.RequiresPermissions('monitor:cache:remove')
  clearCacheAll() {
    return this.cacheService.clearCacheAll()
  }
}
