# 定时任务控制器（薄壳）。端点/权限串逐字对齐 NestJS JobController
class JobController < ApplicationController
  before_action :authenticate!

  # POST monitor/job —— 新增
  def create
    require_permissions!('monitor:job:add')
    JobService.add_job(job_params, current_user_name)
    render_ok
  end

  # GET monitor/job/list —— 分页查询
  def list
    require_permissions!('monitor:job:query')
    offset, limit = pagination
    rows, total = JobService.list(
      job_name: params[:jobName], job_group: params[:jobGroup], status: params[:status],
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET monitor/job/:jobId —— 任务详情
  def show
    require_permissions!('monitor:job:query')
    render_data(JobService.find_by_id(params[:jobId]))
  end

  # PUT monitor/job —— 编辑
  def update
    require_permissions!('monitor:job:edit')
    JobService.update_job(job_params, current_user_name)
    render_ok
  end

  # PUT monitor/job/run —— 立即执行一次
  def run
    require_permissions!('monitor:job:edit')
    job = JobService.find_by_id(params[:jobId])
    JobService.once(job)
    render_ok
  end

  # PUT monitor/job/changeStatus —— 更改状态
  def change_status
    require_permissions!('monitor:job:changeStatus')
    JobService.change_status(params[:jobId], params[:status], current_user_name)
    render_ok
  end

  # DELETE monitor/job/:jobIds —— 删除（逗号分隔）
  def destroy
    require_permissions!('monitor:job:remove')
    JobService.delete_job(params[:jobIds].to_s.split(','))
    render_ok
  end

  # GET monitor/jobLog/list —— 调度日志分页
  def log_list
    require_permissions!('monitor:job:query')
    offset, limit = pagination
    rows, total = JobService.job_log_list(
      job_name: params[:jobName], job_group: params[:jobGroup], status: params[:status],
      begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # DELETE monitor/jobLog/clean —— 清空调度日志
  def clean_log
    require_permissions!('monitor:job:remove')
    JobService.clean_job_log
    render_ok
  end

  # DELETE monitor/jobLog/:jobLogIds —— 删除调度日志
  def destroy_log
    require_permissions!('monitor:job:remove')
    JobService.delete_job_log(params[:jobLogIds].to_s.split(','))
    render_ok
  end

  private

  def job_params
    params.permit(:jobId, :jobName, :jobGroup, :invokeTarget, :cronExpression,
                  :misfirePolicy, :concurrent, :status, :tenantScope, :remark).to_h
  end
end
