# 仪表盘控制器（薄壳）。端点/权限串逐字对齐 NestJS MonDashboardController
# 单接口聚合 server/mysql/redis/clickhouse/process/cluster；逐子系统容错降级，单个异常不拖垮整面板
class DashboardController < ApplicationController
  before_action :authenticate!

  # GET monitor/dashboard —— 仪表盘全量数据
  def index
    require_permissions!('monitor:dashboard:query')
    render_data({
      'server' => {
        'cpu' => safe('cpu', {}) { ServerService.get_cpu },
        'mem' => safe('mem', {}) { ServerService.get_mem },
        'sys' => safe('sys', {}) { ServerService.get_sys },
        'sysFiles' => safe('sysFiles', []) { ServerService.get_sys_files },
        'node' => safe('node', {}) { ServerService.get_node }
      },
      'mysql' => safe('mysql', {}) { DashboardService.get_mysql_status },
      'redis' => safe('redis', { 'info' => {}, 'commandStats' => [], 'dbSize' => 0 }) { DashboardService.get_redis_info },
      'clickhouse' => safe('clickhouse', ClickhouseService.empty_overview) { ClickhouseService.get_overview },
      'process' => safe('process', {}) { DiagnosticsService.process_metrics },
      'cluster' => safe('cluster', { 'workers' => [], 'metrics' => {}, 'slots' => {} }) { WorkerQueryService.all_worker_metrics }
    })
  end

  private

  # 子系统采集容错：失败打完整堆栈返回 fallback，不拖垮整面板
  def safe(label, fallback)
    yield
  rescue StandardError => e
    warn "[dashboard] #{label} 采集失败"
    warn e.full_message
    fallback
  end
end
