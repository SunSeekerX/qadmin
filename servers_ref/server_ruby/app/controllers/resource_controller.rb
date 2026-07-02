# 资源监控控制器（薄壳）。端点/权限串逐字对齐 NestJS MonResourceController
class ResourceController < ApplicationController
  before_action :authenticate!
  before_action -> { require_permissions!('monitor:resource:list') }

  # GET monitor/resource/table-sizes —— 最新表大小快照
  def table_sizes
    render_data(ResourceMonitorService.get_latest_table_sizes)
  end

  # GET monitor/resource/table-sizes/trend —— 指定表大小趋势
  def table_size_trend
    validate! do |v|
      v.required(:tableName, allow_blank: false); v.string(:tableName)
      v.int(:days, min: 1)
    end
    days = params[:days].to_s.empty? ? 7 : params[:days].to_i
    render_data(ResourceMonitorService.get_table_size_trend(params[:tableName], days))
  end

  # GET monitor/resource/redis-memory —— 最新 Redis 内存快照
  def redis_memory
    render_data(ResourceMonitorService.get_latest_redis_memory)
  end

  # GET monitor/resource/redis-memory/history —— Redis 内存历史
  def redis_memory_history
    limit = params[:limit].to_s.empty? ? 24 : params[:limit].to_i
    render_data(ResourceMonitorService.get_redis_memory_history(limit))
  end
end
