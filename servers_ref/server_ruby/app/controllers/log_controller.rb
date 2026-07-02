# 审计日志控制器（薄壳）：操作日志 + 登录日志查询管理。端点/权限串逐字对齐 NestJS LogController
# export 本端用 JSON 列表返回（无 Excel 依赖），数据等价于 list 全量
class LogController < ApplicationController
  before_action :authenticate!

  # GET monitor/operlog/list —— 操作日志分页
  def oper_log_list
    require_permissions!('monitor:operlog:query')
    offset, limit = pagination
    rows, total = LogService.oper_log_list(
      title: params[:title], oper_name: params[:operName], business_type: params[:businessType],
      status: params[:status], begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      order_by_column: params[:orderByColumn], is_asc: params[:isAsc], offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # DELETE monitor/operlog/clean —— 清空操作日志
  def clean_oper_log
    require_permissions!('monitor:operlog:remove')
    LogService.clean_oper_log
    render_ok
  end

  # DELETE monitor/operlog/:operLogIds —— 删除操作日志（逗号分隔）
  def delete_oper_log
    require_permissions!('monitor:operlog:remove')
    LogService.delete_oper_log(params[:operLogIds].to_s.split(','))
    render_ok
  end

  # GET monitor/logininfor/list —— 登录日志分页
  def logininfor_list
    require_permissions!('monitor:logininfor:query')
    offset, limit = pagination
    rows, total = LogService.logininfor_list(
      ipaddr: params[:ipaddr], user_name: params[:userName], status: params[:status],
      begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      order_by_column: params[:orderByColumn], is_asc: params[:isAsc], offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # DELETE monitor/logininfor/clean —— 清空登录日志
  def clean_logininfor
    require_permissions!('monitor:logininfor:remove')
    LogService.clean_logininfor
    render_ok
  end

  # DELETE monitor/logininfor/:logininforIds —— 删除登录日志（逗号分隔）
  def delete_logininfor
    require_permissions!('monitor:logininfor:remove')
    LogService.delete_logininfor(params[:logininforIds].to_s.split(','))
    render_ok
  end
end
