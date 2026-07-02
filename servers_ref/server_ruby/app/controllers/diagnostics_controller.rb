# 性能诊断管理端控制器（薄壳）。端点/权限串逐字对齐 NestJS MonDiagnosticsController
# JWT + monitor:diagnostics:list；密钥敏感端点 + cpu-profile + workers 锁超管 admin
# ruby 不支持真采样：cpu-profile 走 DiagProfileBus.dispatch（本端返回不支持，target=all 让能采的后端采）
class DiagnosticsController < ApplicationController
  before_action :authenticate!
  before_action -> { require_permissions!('monitor:diagnostics:list') }

  # GET monitor/diagnostics/cpu-profile —— CPU 采样（worker 指定目标进程）
  def cpu_profile
    require_roles!('admin')
    sec = clamp(params[:seconds], 10, 1, 60)
    top_n = clamp(params[:top], 30, 1, 200)
    render_data(DiagProfileBus.dispatch(params[:worker], sec, top_n, params[:format] == 'raw'))
  end

  # GET monitor/diagnostics/workers —— 在线 worker 列表（供采样选择目标进程）
  def workers
    require_roles!('admin')
    render_data(DiagProfileBus.list_workers)
  end

  # GET monitor/diagnostics/realtime —— 实时运行指标
  def realtime
    require_roles!('admin')
    render_data(DiagnosticsService.get_realtime_stats)
  end

  # GET monitor/diagnostics/report —— AI 综合诊断报告
  def report
    require_roles!('admin')
    render_data(DiagnosticsService.get_ai_report)
  end

  # GET monitor/diagnostics/diag-key —— 获取 AI 诊断 Key（锁超管）
  def diag_key
    require_roles!('admin')
    render_data({ 'key' => DiagnosticsService.get_diag_key })
  end

  # POST monitor/diagnostics/diag-key/regenerate —— 生成/重置 AI 诊断 Key（锁超管）
  def regenerate_diag_key
    require_roles!('admin')
    render_data({ 'key' => DiagnosticsService.regenerate_diag_key(current_user_name) })
  end

  private

  def clamp(val, default, min, max)
    n = val.to_s.empty? ? default : (Integer(val, exception: false) || default)
    [[n, min].max, max].min
  end
end
