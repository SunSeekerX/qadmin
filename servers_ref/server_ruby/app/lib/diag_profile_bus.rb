require 'json'
require 'securerandom'
require 'socket'

# CPU 采样跨 worker 指令总线（语言无关协同契约 qadmin:diag:profile:cmd）
# 逐字对齐 NestJS MonDiagProfileBusService(mon_diag_profile_bus.service.ts)
# 关键：ruby 不在 PROFILEABLE_LANGS（cpu-profile 真采样是 V8/pprof 专属），本端职责仅两点：
#   1. 订阅总线，收到针对自己的指令时因不支持采样返回 {workerId,lang,error:'ruby 暂不支持采样'} 写回结果 key
#   2. dispatch 时对非 profileable lang 直接返回不支持，不实现真 CPU profiling
class DiagProfileBus
  PROFILEABLE_LANGS = %w[nestjs go rust].freeze
  LANG = 'ruby'.freeze

  class << self
    def redis = RedisConn.conn

    def worker_id
      @worker_id ||= "ruby_#{ENV['HOSTNAME'] || ENV['COMPUTERNAME'] || Socket.gethostname}_#{Process.pid}"
    end

    # ========== 订阅总线（后台线程，独立连接）==========
    # subscribe 阻塞独占连接，故新建一个 Redis 连接专门订阅；收到针对本 worker 的指令写回不支持应答
    def start
      @thread = Thread.new do
        sub = Redis.new(
          host: Env.redis_host, port: Env.redis_port, db: Env.redis_db,
          password: Env.redis_password.empty? ? nil : Env.redis_password
        )
        sub.subscribe(RedisKeys::DIAG_PROFILE_CMD_CHANNEL) do |on|
          on.message do |_channel, message|
            handle_command(message)
          rescue StandardError => e
            warn e.full_message
          end
        end
      rescue StandardError => e
        warn e.full_message
      end
      Rails.logger.info('diag') { 'CPU 采样指令总线已订阅' }
    end

    # 处理指令：仅当 targets 含本 worker 才应答；ruby 不支持采样 → 写回 error 结果
    def handle_command(message)
      cmd = JSON.parse(message)
      targets = cmd['targets']
      return unless targets.is_a?(Array) && targets.include?(worker_id)

      result = { 'workerId' => worker_id, 'lang' => LANG, 'pid' => Process.pid, 'error' => "#{LANG} 暂不支持采样" }
      redis.set(RedisKeys.diag_profile_result(cmd['requestId'], worker_id), result.to_json, ex: RedisKeys::TTL_DIAG_PROFILE_RESULT)
    end

    # ========== dispatch（管理端 cpu-profile 端点调用）==========
    # 本端非 profileable：无 target/指向本端 → 直接返回不支持；target=all/他端 → 走总线让能采的后端采
    def dispatch(target, seconds, top, raw)
      workers = WorkerQueryService.worker_list

      if target.nil? || target.empty?
        # 默认采本端，但 ruby 不支持
        return { 'workerId' => worker_id, 'lang' => LANG, 'error' => "#{LANG} 暂不支持采样" }
      end

      if target == 'all'
        profileable = workers.select { |w| PROFILEABLE_LANGS.include?(w['lang']) }
        request_id = "#{worker_id}_#{SecureRandom.hex(8)}"
        publish_command(request_id, profileable.map { |w| w['id'] }, seconds, top, raw) unless profileable.empty?
        results = workers.map do |w|
          if PROFILEABLE_LANGS.include?(w['lang'])
            await_result(request_id, w['id'], seconds)
          else
            { 'workerId' => w['id'], 'lang' => w['lang'], 'error' => "#{w['lang']} 暂不支持采样" }
          end
        end
        return { 'results' => results }
      end

      tw = workers.find { |w| w['id'] == target }
      return { 'workerId' => target, 'error' => 'worker 不在线' } if tw.nil?
      return { 'workerId' => target, 'lang' => tw['lang'], 'error' => "#{tw['lang']} 暂不支持采样" } unless PROFILEABLE_LANGS.include?(tw['lang'])

      request_id = "#{worker_id}_#{SecureRandom.hex(8)}"
      publish_command(request_id, [target], seconds, top, raw)
      await_result(request_id, target, seconds)
    end

    # 在线 worker 列表（供采样选择目标进程）
    def list_workers = WorkerQueryService.worker_list

    private

    def publish_command(request_id, targets, seconds, top, raw)
      redis.publish(RedisKeys::DIAG_PROFILE_CMD_CHANNEL,
                    { requestId: request_id, targets: targets, seconds: seconds, top: top, raw: raw, wid: worker_id }.to_json)
    end

    # 轮询结果 key，超时返回未响应（对齐 NestJS awaitResult）
    def await_result(request_id, target_worker, seconds)
      key = RedisKeys.diag_profile_result(request_id, target_worker)
      deadline = (Time.now.to_f * 1000) + seconds * 1000 + 10_000
      while (Time.now.to_f * 1000) < deadline
        json = redis.get(key)
        if json
          redis.del(key)
          return JSON.parse(json)
        end
        sleep 0.25
      end
      { 'workerId' => target_worker, 'error' => 'worker 未响应（可能离线、繁忙或不支持采样）' }
    end
  end
end
