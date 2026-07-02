# API 日志控制器（薄壳）：访问日志 + 错误日志查询管理。端点/权限串逐字对齐 NestJS ApiLogController
class ApiLogController < ApplicationController
  before_action :authenticate!

  # GET infra/api-log/access/list —— 访问日志分页
  def access_list
    require_permissions!('infra:api-access-log:query')
    offset, limit = pagination
    rows, total = ApiLogService.access_list(
      request_url: params[:requestUrl], user_id: params[:userId],
      begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET infra/api-log/error/list —— 错误日志分页
  def error_list
    require_permissions!('infra:api-error-log:query')
    offset, limit = pagination
    rows, total = ApiLogService.error_list(
      request_url: params[:requestUrl], process_status: params[:processStatus],
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # PUT infra/api-log/error/:id/process —— 更新错误日志处理状态（1已处理 2已忽略）
  def process_error
    require_permissions!('infra:api-error-log:edit')
    ApiLogService.update_error_process(params[:id], params[:status])
    render_ok
  end

  # DELETE infra/api-log/access/clean —— 清空访问日志
  def clean_access
    require_permissions!('infra:api-access-log:remove')
    ApiLogService.clean_access
    render_ok
  end
end
