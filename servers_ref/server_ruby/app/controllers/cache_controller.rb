# 缓存监控控制器（薄壳）。端点/权限串逐字对齐 NestJS CacheController
class CacheController < ApplicationController
  before_action :authenticate!

  # GET monitor/cache —— redis 信息（缓存监控仪表盘）
  def redis_info
    require_permissions!('monitor:cache:list')
    render_data(CacheService.get_redis_info)
  end

  # GET monitor/cache/getNames —— 缓存名称列表
  def get_names
    require_permissions!('monitor:cache:list')
    render_data(CacheService.get_names)
  end

  # GET monitor/cache/getKeys/:cacheName —— 指定缓存名下的键名列表
  def get_keys
    require_permissions!('monitor:cache:list')
    render_data(CacheService.get_keys(params[:cacheName]))
  end

  # GET monitor/cache/getValue/:cacheName/:cacheKey —— 指定键的缓存内容
  def get_value
    require_permissions!('monitor:cache:list')
    render_data(CacheService.get_value(params[:cacheName], params[:cacheKey]))
  end

  # DELETE monitor/cache/clearCacheName/:cacheName —— 清理指定缓存名
  def clear_cache_name
    require_permissions!('monitor:cache:remove')
    CacheService.clear_cache_name(params[:cacheName])
    render_ok
  end

  # DELETE monitor/cache/clearCacheKey/:cacheKey —— 清理指定键
  def clear_cache_key
    require_permissions!('monitor:cache:remove')
    CacheService.clear_cache_key(params[:cacheKey])
    render_ok
  end

  # DELETE monitor/cache/clearCacheAll —— 清理全部缓存（只清 admin/captcha/sys，排除 workers/lock 运行态）
  def clear_cache_all
    require_permissions!('monitor:cache:remove')
    CacheService.clear_cache_all
    render_ok
  end
end
