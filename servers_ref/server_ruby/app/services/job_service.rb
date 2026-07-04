require 'json'

# 定时任务服务：CRUD + 调度日志 + cron 调度（60s tick 抢分钟桶锁，跨后端恰好执行一次）
# 逐行对齐 NestJS JobService(mon_job.service.ts) / Go job_service.go
# handler 注册表：invoke_target(命名 key) -> 执行函数；本端未注册的 handler 跳过，交给实现了的后端
class JobService
  WINDOW_LOCK_TTL_MS = RedisKeys::WINDOW_LOCK_TTL_MS  # 分钟桶锁 PX90s
  RUN_LOCK_TTL_MS = RedisKeys::RUN_LOCK_TTL_MS        # 禁止并发运行锁 PX 1h
  MAX_BACKFILL_MINS = 7 * 24 * 60                     # misfire 补偿最多回溯 7 天，防 lastTick 损坏海量空转

  class << self
    def redis = RedisConn.conn

    # handler 注册表（类级别单例）。内置 demo handler（纯演示无副作用，移植 NestJS）
    def handlers
      @handlers ||= {
        'demo' => lambda { |_tenant_id|
          Rails.logger.info('job') { "demo 定时任务执行 #{Time.now.utc.strftime('%Y-%m-%dT%H:%M:%SZ')}" }
          sleep 10
        }
      }
    end

    def register_handler(name, &fn) = handlers[name] = fn

    # ========== 调度循环 ==========

    # 每 60s tick：到点的启用任务抢分布式锁，跨后端恰好执行一次
    def tick
      now = Time.now.utc
      current_minute = now.to_i / 60
      rows, = list(status: '0', offset: 0, limit: 0)
      rows.each do |job|
        job_id = job['jobId']
        buckets = due_minute_buckets(job_id, job['cronExpression'], current_minute, job['misfirePolicy'] || '3')
        next if buckets.empty?

        handler = handlers[job['invokeTarget']]
        next if handler.nil? # 本端未实现该 handler，交给实现了的后端

        buckets.each do |bucket|
          # 锁 key = qadmin:lock:cron:{jobId}:{minuteBucket}，SET NX PX90000，不释放靠 TTL 过期
          token = CronLock.try_acquire(RedisKeys.cron_window_lock(job_id, bucket), WINDOW_LOCK_TTL_MS)
          next if token.nil?

          run_job(job, handler)
        end
        redis.set(RedisKeys.cron_last_tick_minute(job_id), current_minute.to_s)
      end
    end

    # 返回本轮应执行的 minute buckets（对齐 NestJS dueMinuteBuckets）
    # 3=放弃执行仅当前分钟；2=补最近一个漏跑；1=补齐上轮 tick 后所有漏跑窗口
    def due_minute_buckets(job_id, expr, current_minute, misfire_policy)
      expr5 = CronMatch.normalize(expr)
      stored = redis.get(RedisKeys.cron_last_tick_minute(job_id))
      last_tick = stored && stored.match?(/\A\d+\z/) ? stored.to_i : nil
      start_minute = current_minute
      unless last_tick.nil?
        start_minute = [last_tick + 1, 0].max
        floor = current_minute - MAX_BACKFILL_MINS
        start_minute = floor if start_minute < floor # 安全边界：lastTick 损坏/长期停机限制回溯量
      end
      missed = []
      (start_minute...current_minute).each do |bucket|
        missed << bucket if CronMatch.matches_minute?(expr5, Time.at(bucket * 60 + 59).utc)
      end
      current_due = CronMatch.matches_minute?(expr5, Time.at(current_minute * 60 + 59).utc)
      case misfire_policy
      when '1'
        current_due ? missed + [current_minute] : missed
      when '2'
        if missed.any?
          [missed.last]
        else
          current_due ? [current_minute] : []
        end
      else # '3'
        current_due ? [current_minute] : []
      end
    end

    # 执行任务并记录调度日志（对齐 NestJS runJob）
    # 返回 false 表示因禁止并发被跳过（不报错，Once 据此报错）
    def run_job(job, handler)
      jl = {
        job_name: job['jobName'], job_group: job['jobGroup'],
        invoke_target: job['invokeTarget'], create_time: Time.now.utc
      }
      begin
        if job['tenantScope'] == '1' && TenantContext.enabled?
          run_per_tenant(handler)
        elsif job['concurrent'] == '1'
          # 禁止并发：抢运行锁，正在运行则跳过（对齐 NestJS withLock(runLockKey)）
          result = CronLock.with_run_lock(RedisKeys.cron_run_lock(job['jobId']), RUN_LOCK_TTL_MS) do
            handler.call(0)
          end
          return false if result == :not_acquired
        else
          handler.call(0)
        end
        jl[:job_message] = '执行成功'
        jl[:status] = '0'
      rescue StandardError => e
        warn e.full_message
        jl[:job_message] = '执行失败了'
        jl[:exception_info] = e.message.to_s[0, 2000]
        jl[:status] = '1'
      end
      add_job_log(jl)
      true
    end

    # 按租户遍历执行（tenantScope='1'）。Ruby 用 TenantContext.run 显式建立上下文
    def run_per_tenant(handler)
      ids = TenantService.simple_list.map { |t| t['tenantId'] }
      ids.each { |tid| TenantContext.run(tid) { handler.call(tid) } }
    end

    # 立即执行一次（用户手动触发，不抢分钟桶锁；禁止并发仍受运行锁约束）
    def once(job)
      handler = handlers[job['invokeTarget']]
      raise ApiException.new('该任务的 handler 未注册，无法执行') if handler.nil?

      executed = run_job(job, handler)
      raise ApiException.new('任务仍在运行，已按禁止并发策略跳过') unless executed
    end

    # 校验 invoke_target 是已注册 handler（新增/编辑保存时校验）
    def analysis_invoke_target(invoke_target)
      raise ApiException.new("调用目标未注册: #{invoke_target}") unless handlers.key?(invoke_target)
    end

    # ========== CRUD ==========

    def add_job(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      analysis_invoke_target(attrs['invokeTarget'])
      now = Time.now.utc
      MonJob.new(build_row(attrs).merge(create_by: user_name, update_by: user_name, create_time: now, update_time: now)).save!
    end

    def update_job(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      analysis_invoke_target(attrs['invokeTarget'])
      MonJob.where(job_id: attrs['jobId'].to_i)
            .update_all(build_row(attrs).merge(update_by: user_name, update_time: Time.now.utc))
    end

    # 分页查询：jobName 模糊、jobGroup/status 精确，ORDER BY create_time ASC
    def list(job_name: nil, job_group: nil, status: nil, offset: 0, limit: 0)
      q = MonJob.all
      q = q.where('job_name LIKE ?', "%#{job_name}%") if job_name && !job_name.empty?
      q = q.where(job_group: job_group) if job_group && !job_group.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| job_row(r) }, total]
    end

    def find_by_id(job_id)
      row = MonJob.where(job_id: job_id).first
      row ? job_row(row) : nil
    end

    def delete_job(job_id_arr)
      ids = job_id_arr.map(&:to_i).select(&:positive?)
      MonJob.where(job_id: ids).delete_all unless ids.empty?
    end

    def change_status(job_id, status, update_by)
      MonJob.where(job_id: job_id.to_i).update_all(status: status, update_by: update_by, update_time: Time.now.utc)
    end

    # ========== 调度日志 ==========

    def add_job_log(jl)
      MonJobLog.new(jl).save!
    end

    # 分页查询：jobName 模糊、jobGroup/status 精确、createTime 范围，ORDER BY create_time ASC
    def job_log_list(job_name: nil, job_group: nil, status: nil, begin_time: nil, end_time: nil, offset: 0, limit: 0)
      q = MonJobLog.all
      q = q.where('job_name LIKE ?', "%#{job_name}%") if job_name && !job_name.empty?
      q = q.where(job_group: job_group) if job_group && !job_group.empty?
      q = q.where(status: status) if status && !status.empty?
      q = q.where('create_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('create_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| job_log_row(r) }, total]
    end

    def delete_job_log(job_log_id_arr)
      ids = job_log_id_arr.map(&:to_i).select(&:positive?)
      MonJobLog.where(job_log_id: ids).delete_all unless ids.empty?
    end

    def clean_job_log
      MonJobLog.delete_all
    end

    private

    # 新增/编辑写入列集（对齐 NestJS 实体字段）
    def build_row(attrs)
      {
        job_name: attrs['jobName'], job_group: attrs['jobGroup'], invoke_target: attrs['invokeTarget'],
        cron_expression: attrs['cronExpression'], misfire_policy: attrs['misfirePolicy'],
        concurrent: attrs['concurrent'], status: attrs['status'],
        tenant_scope: attrs['tenantScope'], remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end

    def job_row(r)
      {
        'jobId' => r.job_id, 'jobName' => r.job_name, 'jobGroup' => r.job_group,
        'invokeTarget' => r.invoke_target, 'cronExpression' => r.cron_expression,
        'misfirePolicy' => r.misfire_policy, 'concurrent' => r.concurrent, 'status' => r.status,
        'tenantScope' => r.tenant_scope, 'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def job_log_row(r)
      {
        'jobLogId' => r.job_log_id, 'jobName' => r.job_name, 'jobGroup' => r.job_group,
        'invokeTarget' => r.invoke_target, 'jobMessage' => r.job_message, 'status' => r.status,
        'exceptionInfo' => r.exception_info, 'createTime' => r.create_time
      }
    end
  end
end
