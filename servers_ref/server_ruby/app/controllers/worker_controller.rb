# Worker 集群监控控制器（薄壳）。端点/权限串逐字对齐 NestJS MonWorkerController
# trends 趋势采样本端未实现（无 EL/GC 采样），返回空对象
class WorkerController < ApplicationController
  before_action :authenticate!

  # GET monitor/worker/list —— 在线 worker 列表
  def list
    require_permissions!('monitor:resource:list')
    render_data(WorkerQueryService.worker_list)
  end

  # GET monitor/worker/metrics —— 聚合所有 worker 指标
  def metrics
    require_permissions!('monitor:resource:list')
    render_data(WorkerQueryService.all_worker_metrics)
  end

  # GET monitor/worker/trends —— 趋势采样（本端未采样，返回空）
  def trends
    require_permissions!('monitor:resource:list')
    render_data({})
  end
end
