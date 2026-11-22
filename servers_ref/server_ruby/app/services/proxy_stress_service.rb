require 'json'
require 'net/http'
require 'uri'
require 'securerandom'
require 'socket'

# 代理压测服务：Redis 全局任务态 + Pub/Sub 进度/停止 + active_count 并发限制 + 跨 worker SSE
# 逐字对齐 NestJS ProxyStressService(proxy_stress.service.ts) 的任务运行态契约：
#   - qadmin:proxy:stress:task:{taskId}      Hash{status,ticket,createdAt,proxyId,mode,result?,error?} TTL 10min，任何 worker 可读
#   - qadmin:proxy:stress:progress:{taskId}  Pub/Sub 进度快照广播，SSE 订阅
#   - qadmin:proxy:stress:stop:{taskId}      Pub/Sub 跨 worker 停止信号，运行任务的 worker 订阅后 abort
#   - qadmin:proxy:stress:active_count       String INCR/DECR 原子，全局并发上限 STRESS_MAX_CONCURRENT_TASKS=2
#
# 负载生成引擎：HTTP/HTTPS 代理走 Net::HTTP proxy（count/duration/step/explore/bandwidth 模式）。
# SOCKS 代理 + socks_diag 模式：Ruby 标准库不支持 SOCKS，记 knownGap（任务以 error 收尾，与 health check 一致）。
class ProxyStressService
  RENEW_INTERVAL_SEC = 60
  PROGRESS_INTERVAL_SEC = 1

  # ========== 预设目标（逐字对齐 NestJS PRESET_TARGETS）==========
  PRESET_TARGETS = [
    { 'id' => 'google', 'label' => 'Google', 'url' => 'https://www.google.com', 'method' => 'HEAD' },
    { 'id' => 'cloudflare', 'label' => 'Cloudflare', 'url' => 'https://1.1.1.1/cdn-cgi/trace', 'method' => 'GET' },
    { 'id' => 'openai', 'label' => 'OpenAI API', 'url' => 'https://api.openai.com/v1/models', 'method' => 'GET' },
    { 'id' => 'anthropic', 'label' => 'Anthropic API', 'url' => 'https://api.anthropic.com/v1/messages', 'method' => 'GET' },
    { 'id' => 'gemini', 'label' => 'Gemini API', 'url' => 'https://generativelanguage.googleapis.com/$discovery/rest', 'method' => 'GET' },
    { 'id' => 'httpbin', 'label' => 'HTTPBin', 'url' => 'https://httpbin.org/get', 'method' => 'GET' }
  ].freeze

  # ========== 输入上限（逐字对齐 NestJS LIMITS）==========
  LIMITS = {
    concurrency: 500, total_count: 100_000, duration_sec: 300, timeout_sec: 60,
    step_seconds: 60, bandwidth_samples: 20, socks_samples: 20, keep_alive_sec: 120,
    steps_length: 10, step_max: 1000
  }.freeze

  VALID_MODES = %w[count duration step bandwidth explore socks_diag].freeze
  VALID_METHODS = %w[HEAD GET POST PUT DELETE OPTIONS].freeze
  TERMINAL_STATUSES = %w[done error stopped].freeze

  # 简单中断标记（GIL 下布尔读写原子）
  class Abort
    def initialize = @aborted = false
    def abort! = @aborted = true
    def aborted? = @aborted
  end

  class << self
    def redis = RedisConn.conn

    def shard_id = ProxyPoolService.shard_id

    # 本 worker 运行中的任务：taskId => Abort（跨 worker stop 信号据此 abort）
    def local_tasks = @local_tasks ||= {}
    def local_mutex = @local_mutex ||= Mutex.new

    # ========== 跨 worker 停止信号订阅（后台线程，独立连接）==========
    # 任何 worker PUBLISH stop:{taskId}，运行该任务的 worker 收到后 abort。对齐 NestJS subscribeStopChannel
    def start_stop_subscriber
      @thread = Thread.new do
        sub = Redis.new(
          host: Env.redis_host, port: Env.redis_port, db: Env.redis_db,
          password: Env.redis_password.empty? ? nil : Env.redis_password
        )
        sub.psubscribe(ProxyRedisKeys::STRESS_STOP_PATTERN) do |on|
          on.pmessage do |_pattern, channel, _message|
            task_id = channel.split(':').last
            ab = local_mutex.synchronize { local_tasks[task_id] }
            ab&.abort!
          rescue StandardError => e
            warn e.full_message
          end
        end
      rescue StandardError => e
        warn e.full_message
      end
      Rails.logger.info('proxy') { '压测停止信号总线已订阅' }
    end

    def preset_targets = PRESET_TARGETS

    # 运行中任务仅从当前租户索引读取，批量回读并校验元数据。
    def list_tasks
      tenant_id = BizProxy.current_tenant_id
      index_key = ProxyRedisKeys.stress_tenant_tasks(tenant_id)
      tasks = []
      stale = []
      redis.smembers(index_key).each_slice(500) do |ids|
        rows = redis.pipelined { |pipe| ids.each { |id| pipe.hgetall(ProxyRedisKeys.stress_task(id)) } }
        ids.zip(rows).each do |task_id, data|
          unless data['status'] == 'running' && data['tenantId'].to_i == tenant_id
            stale << task_id
            next
          end

          tasks << {
            'taskId' => task_id,
            'status' => data['status'],
            'createdAt' => data['createdAt'].to_i,
            'proxyId' => data['proxyId'].to_i,
            'mode' => data['mode'] || ''
          }
        end
      end
      redis.srem(index_key, stale) unless stale.empty?
      tasks.sort_by { |t| -t['createdAt'] }
    end

    # ========== 任务管理（Redis 全局态）==========

    # 启动任务：原子检查并发 → 写 task Hash → 后台线程跑压测 → 进度 Pub/Sub。对齐 NestJS startTask
    def start_task(req)
      validate_and_clamp(req)
      proxy = BizProxy.where(id: req['proxyId']).first || raise(BizError.call('NOT_FOUND'))
      tenant_id = BizProxy.current_tenant_id
      index_key = ProxyRedisKeys.stress_tenant_tasks(tenant_id)

      active = redis.incr(ProxyRedisKeys::STRESS_ACTIVE_COUNT)
      if active > ProxyRedisKeys::STRESS_MAX_CONCURRENT_TASKS
        redis.decr(ProxyRedisKeys::STRESS_ACTIVE_COUNT)
        raise ApiException.new("最多同时运行 #{ProxyRedisKeys::STRESS_MAX_CONCURRENT_TASKS} 个压测任务")
      end
      redis.expire(ProxyRedisKeys::STRESS_ACTIVE_COUNT, ProxyRedisKeys::STRESS_ACTIVE_COUNT_TTL)

      task_id = SecureRandom.hex(16)
      ticket = SecureRandom.hex(16)
      abort = Abort.new
      task_key = ProxyRedisKeys.stress_task(task_id)

      local_mutex.synchronize { local_tasks[task_id] = abort }
      redis.hset(task_key, 'status', 'running', 'ticket', ticket,
                 'tenantId', tenant_id.to_s,
                 'createdAt', (Time.now.to_f * 1000).to_i.to_s, 'proxyId', req['proxyId'].to_s, 'mode', req['mode'])
      redis.expire(task_key, ProxyRedisKeys::STRESS_TASK_TTL)
      redis.sadd(index_key, task_id)
      redis.expire(index_key, ProxyRedisKeys::STRESS_TASK_TTL)

      Thread.new { run_task(task_id, task_key, req, abort, proxy, tenant_id) }

      { 'taskId' => task_id, 'ticket' => ticket }
    end

    # 停止任务：本 worker 直接 abort；否则 PUBLISH stop 信号给运行该任务的 worker（幂等）。对齐 NestJS stopTask
    def stop_task(task_id)
      task = redis.hgetall(ProxyRedisKeys.stress_task(task_id))
      raise BizError.call('NOT_FOUND') if task['status'].nil? || task['tenantId'].to_i != BizProxy.current_tenant_id
      ab = local_mutex.synchronize { local_tasks[task_id] }
      if ab
        ab.abort!
        return
      end
      status = task['status']
      return if status.nil? || status != 'running'

      redis.publish(ProxyRedisKeys.stress_stop_channel(task_id), 'stop')
      nil
    end

    # ========== 输入校验和上限（逐字对齐 NestJS validateAndClamp）==========

    def validate_and_clamp(req)
      req['targetUrl'] = req['targetUrl'].is_a?(String) && !req['targetUrl'].empty? ? req['targetUrl'] : 'https://www.google.com'

      method = req['method'].is_a?(String) ? req['method'].upcase : ''
      req['method'] = VALID_METHODS.include?(method) ? method : 'HEAD'

      mode = req['mode'].is_a?(String) ? req['mode'] : ''
      raise ApiException.new("无效的压测模式: #{mode.empty? ? '(空)' : mode}，可选: #{VALID_MODES.join(', ')}") unless VALID_MODES.include?(mode)

      req['mode'] = mode
      req['concurrency'] = clamp(req['concurrency'], 1, 10, LIMITS[:concurrency])
      req['totalCount'] = clamp(req['totalCount'], 1, 100, LIMITS[:total_count])
      req['durationSec'] = clamp(req['durationSec'], 1, 10, LIMITS[:duration_sec])
      req['timeoutSec'] = clamp(req['timeoutSec'], 1, 15, LIMITS[:timeout_sec])

      case mode
      when 'step'
        req['steps'] = [10, 50, 100, 200] unless req['steps'].is_a?(Array) && !req['steps'].empty?
        req['steps'] = req['steps'].first(LIMITS[:steps_length]).map { |s| clamp(s, 1, 10, LIMITS[:step_max]) }
        req['stepSeconds'] = clamp(req['stepSeconds'], 5, 10, LIMITS[:step_seconds])
      when 'bandwidth'
        req['bandwidthUrl'] = req['bandwidthUrl'].is_a?(String) && !req['bandwidthUrl'].empty? ? req['bandwidthUrl'] : 'https://speed.cloudflare.com/__down?bytes=10000000'
        req['bandwidthSamples'] = clamp(req['bandwidthSamples'], 1, 3, LIMITS[:bandwidth_samples])
      when 'explore'
        req['errorThreshold'] = clamp(req['errorThreshold'], 1, 15, 100)
        req['latencyThreshold'] = clamp(req['latencyThreshold'], 100, 5000, 30_000)
        req['stepSeconds'] = clamp(req['stepSeconds'], 5, 10, LIMITS[:step_seconds])
      when 'socks_diag'
        req['socksSamples'] = clamp(req['socksSamples'], 1, 5, LIMITS[:socks_samples])
        req['keepAliveSec'] = clamp(req['keepAliveSec'], 5, 30, LIMITS[:keep_alive_sec])
      end
    end

    # ========== SSE 流式推送（任何 worker 可 serve）。对齐 NestJS streamSSE ==========
    # 由 ProxyStreamController(ActionController::Live) 调用，stream 为 response.stream
    def stream_sse(task_id, ticket, stream, render_json)
      task_key = ProxyRedisKeys.stress_task(task_id)
      data = redis.hgetall(task_key)
      if data['status'].nil? || data['status'].empty?
        render_json.call(404, { 'error' => '任务不存在' })
        return
      end
      if ticket.nil? || ticket.empty? || ticket != data['ticket']
        render_json.call(403, { 'error' => 'ticket 无效' })
        return
      end

      write_sse(stream, { 'type' => 'connected', 'data' => { 'taskId' => task_id, 'status' => data['status'] } })

      # 初次读取已是终态
      if TERMINAL_STATUSES.include?(data['status'])
        write_terminal(stream, data)
        return
      end

      # 订阅进度 channel（独立连接，subscribe 阻塞）；on.subscribe 后回读终态消除竞态
      channel = ProxyRedisKeys.stress_progress_channel(task_id)
      sub = Redis.new(host: Env.redis_host, port: Env.redis_port, db: Env.redis_db,
                      password: Env.redis_password.empty? ? nil : Env.redis_password)
      begin
        sub.subscribe(channel) do |on|
          on.subscribe do
            recheck = redis.hgetall(task_key)
            if TERMINAL_STATUSES.include?(recheck['status'])
              write_terminal(stream, recheck)
              sub.unsubscribe(channel)
            end
          end
          on.message do |_ch, message|
            snap = JSON.parse(message)
            write_sse(stream, snap)
            sub.unsubscribe(channel) if TERMINAL_STATUSES.include?(snap['type'])
          rescue JSON::ParserError => e
            warn e.full_message
          end
        end
      rescue IOError, Errno::EPIPE => e
        # 客户端断开：stream.write 抛错，结束订阅
        warn e.full_message
      ensure
        sub.close rescue nil
      end
    end

    private

    # NaN 安全 clamp：非有限数视为 def（对齐 NestJS clamp）
    def clamp(val, min, def_val, max)
      n = Float(val) rescue nil
      n = def_val if n.nil? || !n.finite?
      [[n, min].max, max].min.to_i
    end

    # 后台线程跑压测全过程：续租 TTL + 进度回调 + 终态写回 + active_count DECR
    def run_task(task_id, task_key, req, abort, proxy, tenant_id)
      index_key = ProxyRedisKeys.stress_tenant_tasks(tenant_id)
      renew = Thread.new do
        until abort.aborted?
          sleep RENEW_INTERVAL_SEC
          redis.expire(task_key, ProxyRedisKeys::STRESS_TASK_TTL)
          redis.expire(index_key, ProxyRedisKeys::STRESS_TASK_TTL)
          redis.expire(ProxyRedisKeys::STRESS_ACTIVE_COUNT, ProxyRedisKeys::STRESS_ACTIVE_COUNT_TTL)
        end
      rescue StandardError => e
        warn e.full_message
      end

      on_progress = ->(snap) { redis.publish(ProxyRedisKeys.stress_progress_channel(task_id), JSON.generate(snap)) }

      begin
        result = run_stress_test(req, proxy, abort, on_progress)
        status = abort.aborted? ? 'stopped' : 'done'
        redis.hset(task_key, 'status', status, 'result', JSON.generate(result))
        redis.expire(task_key, ProxyRedisKeys::STRESS_TASK_TTL)
        redis.publish(ProxyRedisKeys.stress_progress_channel(task_id), JSON.generate({ 'type' => status, 'data' => result }))
      rescue StandardError => e
        warn e.full_message
        redis.hset(task_key, 'status', 'error', 'error', e.message)
        redis.expire(task_key, ProxyRedisKeys::STRESS_TASK_TTL)
        redis.publish(ProxyRedisKeys.stress_progress_channel(task_id), JSON.generate({ 'type' => 'error', 'data' => { 'error' => e.message } }))
      ensure
        abort.abort! # 终止续租线程
        renew.join rescue nil
        local_mutex.synchronize { local_tasks.delete(task_id) }
        redis.srem(index_key, task_id)
        redis.decr(ProxyRedisKeys::STRESS_ACTIVE_COUNT)
      end
    end

    # 模式分发。对齐 NestJS runStressTest
    def run_stress_test(req, proxy, abort, on_progress)
      # 代理在请求作用域内完成归属校验，后台只消费已加载快照，不持有数据库连接。
      result =
        case req['mode']
        when 'step' then run_step_mode(proxy, req, abort, on_progress)
        when 'duration' then run_duration_mode(proxy, req, abort, on_progress)
        when 'bandwidth' then run_bandwidth_mode(proxy, req, abort, on_progress)
        when 'explore' then run_explore_mode(proxy, req, abort, on_progress)
        when 'socks_diag' then raise 'Ruby 参考实现不支持 SOCKS 诊断模式（标准库无 SOCKS 支持）'
        else run_count_mode(proxy, req, abort, on_progress)
        end

      result['proxyId'] = proxy.id
      result['proxyName'] = proxy.name
      result['proxyUrl'] = mask_proxy_url(proxy.url)
      result['targetUrl'] = req['targetUrl']
      result['mode'] = req['mode']
      result
    end

    # ========== 各模式 ==========

    def run_count_mode(proxy, req, abort, on_progress)
      collector = Collector.new
      start_ms = now_ms
      timer = progress_timer(abort, on_progress) { collector.snapshot(start_ms, req['totalCount'], req['concurrency']) }
      run_concurrent(req['totalCount'], req['concurrency'], abort) do
        do_request(req['method'], req['targetUrl'], proxy.url, req['timeoutSec'], collector, abort)
      end
      timer[:stop].abort!
      collector.build_result(now_ms - start_ms, req['concurrency'])
    end

    def run_duration_mode(proxy, req, abort, on_progress)
      collector = Collector.new
      start_ms = now_ms
      timer = progress_timer(abort, on_progress) { collector.snapshot(start_ms, 0, req['concurrency']) }
      run_for_duration(req['durationSec'] * 1000, req['concurrency'], abort) do
        do_request(req['method'], req['targetUrl'], proxy.url, req['timeoutSec'], collector, abort)
      end
      timer[:stop].abort!
      collector.build_result(now_ms - start_ms, req['concurrency'])
    end

    def run_step_mode(proxy, req, abort, on_progress)
      all = Collector.new
      total_start = now_ms
      step_results = []
      req['steps'].each do |concurrency|
        next if concurrency < 1 || abort.aborted?

        step_c = Collector.new
        step_start = now_ms
        timer = progress_timer(abort, on_progress) do
          snap = step_c.snapshot(step_start, 0, concurrency)
          snap['type'] = 'progress'
          snap
        end
        run_for_duration(req['stepSeconds'] * 1000, concurrency, abort) do
          do_request(req['method'], req['targetUrl'], proxy.url, req['timeoutSec'], step_c, abort)
        end
        timer[:stop].abort!
        step_res = step_c.build_step_result(now_ms - step_start, concurrency)
        step_results << step_res
        all.merge(step_c)
        on_progress.call({ 'type' => 'step_complete', 'data' => step_res })
      end
      final_c = step_results.empty? ? 0 : step_results.last['concurrency']
      result = all.build_result(now_ms - total_start, final_c)
      result['steps'] = step_results
      result
    end

    def run_explore_mode(proxy, req, abort, on_progress)
      all = Collector.new
      total_start = now_ms
      step_results = []
      max_concurrency = 0
      deadline = now_ms + req['durationSec'] * 1000
      concurrency = 5
      while !abort.aborted? && now_ms < deadline
        step_c = Collector.new
        step_start = now_ms
        remain = [req['stepSeconds'] * 1000, deadline - now_ms].min
        break if remain <= 0

        timer = progress_timer(abort, on_progress) do
          snap = step_c.snapshot(step_start, 0, concurrency)
          snap['type'] = 'progress'
          snap
        end
        run_for_duration(remain, concurrency, abort) do
          do_request(req['method'], req['targetUrl'], proxy.url, req['timeoutSec'], step_c, abort)
        end
        timer[:stop].abort!
        step_res = step_c.build_step_result(now_ms - step_start, concurrency)
        step_results << step_res
        all.merge(step_c)
        on_progress.call({ 'type' => 'step_complete', 'data' => step_res })

        break if step_res['errorRate'] > req['errorThreshold'] || step_res['latencyP95'] > req['latencyThreshold']

        max_concurrency = concurrency
        concurrency *= 2
      end
      final_c = max_concurrency.positive? ? max_concurrency : (step_results.empty? ? 0 : step_results.first['concurrency'])
      result = all.build_result(now_ms - total_start, final_c)
      result['steps'] = step_results
      result['maxConcurrency'] = max_concurrency
      result
    end

    def run_bandwidth_mode(proxy, req, abort, on_progress)
      timeout = [req['timeoutSec'], 60].max
      collector = Collector.new
      speeds = []
      total_bytes = 0
      total_time = 0
      start_ms = now_ms
      samples = req['bandwidthSamples']
      i = 0
      while i < samples && !abort.aborted?
        dl_start = now_ms
        begin
          bytes, time_ms = download_full(req['bandwidthUrl'], proxy.url, timeout, abort)
          collector.record_success(time_ms)
          total_bytes += bytes
          total_time += time_ms
          speeds << (bytes * 8).to_f / (time_ms / 1000.0) / 1_000_000 if time_ms.positive?
        rescue StandardError => e
          break if abort.aborted?

          collector.record_error(classify_error(e), now_ms - dl_start)
        end
        on_progress.call({ 'type' => 'progress', 'completed' => i + 1, 'total' => samples, 'elapsedMs' => now_ms - start_ms })
        i += 1
      end
      result = collector.build_result(now_ms - start_ms, 1)
      unless speeds.empty?
        avg = speeds.sum / speeds.length
        variance = speeds.sum { |s| (s - avg)**2 } / speeds.length
        result['bandwidth'] = {
          'downloadBytes' => total_bytes, 'downloadTimeMs' => total_time,
          'speedBytesPerSec' => total_time.positive? ? (total_bytes * 1000 / total_time).round : 0,
          'speedMbps' => round2(avg), 'samples' => speeds.length,
          'speedMinMbps' => round2(speeds.min), 'speedMaxMbps' => round2(speeds.max),
          'speedAvgMbps' => round2(avg), 'speedStdDevMbps' => round2(Math.sqrt(variance))
        }
      end
      result
    end

    # ========== HTTP 执行（Net::HTTP proxy；SOCKS 不支持记 knownGap）==========

    def do_request(method, target_url, proxy_url, timeout_sec, collector, abort)
      start = now_ms
      begin
        code = http_request(method, target_url, proxy_url, timeout_sec)
        latency = now_ms - start
        if code >= 200 && code < 400
          collector.record_success(latency)
        else
          collector.record_error("http_#{code}", latency)
        end
      rescue StandardError => e
        return if abort.aborted?

        collector.record_error(classify_error(e), now_ms - start)
      end
    end

    # 经代理发一次请求，返回状态码。SOCKS 代理抛错（标准库不支持）
    def http_request(method, target_url, proxy_url, timeout_sec)
      proxy = URI.parse(proxy_url)
      raise "SOCKS 代理压测暂不支持(Ruby 参考实现): #{proxy.scheme}" if proxy.scheme.to_s.start_with?('socks')

      target = URI.parse(target_url)
      http = build_http(target, proxy, timeout_sec)
      req_class = Net::HTTP.const_get(method.capitalize) rescue Net::HTTP::Get
      res = http.request(req_class.new(target.request_uri))
      res.code.to_i
    end

    # 经代理完整下载，返回 [bytes, time_ms]
    def download_full(url, proxy_url, timeout_sec, _abort)
      proxy = URI.parse(proxy_url)
      raise "SOCKS 代理压测暂不支持(Ruby 参考实现): #{proxy.scheme}" if proxy.scheme.to_s.start_with?('socks')

      target = URI.parse(url)
      http = build_http(target, proxy, timeout_sec)
      start = now_ms
      bytes = 0
      http.request(Net::HTTP::Get.new(target.request_uri)) do |res|
        res.read_body { |chunk| bytes += chunk.bytesize }
      end
      [bytes, now_ms - start]
    end

    def build_http(target, proxy, timeout_sec)
      http = Net::HTTP.new(target.host, target.port, proxy.host, proxy.port,
                           proxy.user && URI.decode_www_form_component(proxy.user),
                           proxy.password && URI.decode_www_form_component(proxy.password))
      http.use_ssl = target.scheme == 'https'
      http.verify_mode = OpenSSL::SSL::VERIFY_NONE if http.use_ssl
      http.open_timeout = timeout_sec
      http.read_timeout = timeout_sec
      http
    end

    # 错误分类（逐字对齐 NestJS classifyError）
    def classify_error(err)
      msg = err.message.to_s
      return 'timeout' if msg =~ /timeout|ETIMEDOUT|deadline/i
      return 'conn_refused' if msg =~ /ECONNREFUSED|connection refused/i
      return 'socks_error' if msg =~ /socks/i
      return 'tls_error' if msg =~ /tls|certificate|x509|ssl/i
      return 'dns_error' if msg =~ /ENOTFOUND|no such host|getaddrinfo|resolve/i
      return 'conn_reset' if msg =~ /ECONNRESET|broken pipe|EOF/i
      return 'fd_exhaustion' if msg =~ /EMFILE|too many open/i

      'other'
    end

    # ========== 并发执行辅助 ==========

    def run_concurrent(count, concurrency, abort)
      done = 0
      lock = Mutex.new
      [concurrency, count].min.times.map do
        Thread.new do
          loop do
            n = lock.synchronize { (done < count && !abort.aborted?) ? (done += 1) : nil }
            break if n.nil?

            yield
          end
        end
      end.each(&:join)
    end

    def run_for_duration(duration_ms, concurrency, abort)
      deadline = now_ms + duration_ms
      concurrency.times.map do
        Thread.new { yield while now_ms < deadline && !abort.aborted? }
      end.each(&:join)
    end

    # 进度上报定时线程：每 1s 调一次 on_progress(快照)。返回 { stop: Abort } 用于停止
    def progress_timer(abort, on_progress)
      stop = Abort.new
      thread = Thread.new do
        until stop.aborted? || abort.aborted?
          sleep PROGRESS_INTERVAL_SEC
          on_progress.call(yield) unless stop.aborted? || abort.aborted?
        end
      rescue StandardError => e
        warn e.full_message
      end
      { stop: stop, thread: thread }
    end

    def now_ms = (Process.clock_gettime(Process::CLOCK_MONOTONIC) * 1000).to_i

    def round2(n) = (n * 100).round / 100.0

    def mask_proxy_url(url)
      u = URI.parse(url)
      u.user = '***' if u.user
      u.password = '***' if u.password
      u.to_s
    rescue StandardError => e
      warn e.full_message
      url
    end

    # SSE 写一帧
    def write_sse(stream, snap)
      stream.write("data: #{JSON.generate(snap)}\n\n")
    end

    # 终态帧（result 或 error）
    def write_terminal(stream, data)
      if data['result'] && !data['result'].empty?
        write_sse(stream, { 'type' => data['status'], 'data' => JSON.parse(data['result']) })
      elsif data['error'] && !data['error'].empty?
        write_sse(stream, { 'type' => data['status'], 'data' => { 'error' => data['error'] } })
      end
    end
  end

  # ========== 延迟收集器（线程安全；逐字对齐 NestJS LatencyCollector）==========
  class Collector
    def initialize
      @latencies = []
      @success = 0
      @fail = 0
      @errors = Hash.new(0)
      @mutex = Mutex.new
    end

    def record_success(latency_ms)
      @mutex.synchronize { @latencies << latency_ms; @success += 1 }
    end

    def record_error(err_type, latency_ms)
      @mutex.synchronize do
        @latencies << latency_ms if latency_ms.positive?
        @fail += 1
        @errors[err_type] += 1
      end
    end

    def merge(other)
      o = other.snapshot_data
      @mutex.synchronize do
        @latencies.concat(o[:latencies])
        @success += o[:success]
        @fail += o[:fail]
        o[:errors].each { |k, v| @errors[k] += v }
      end
    end

    def snapshot_data
      @mutex.synchronize { { latencies: @latencies.dup, success: @success, fail: @fail, errors: @errors.dup } }
    end

    # 实时进度快照（对齐 NestJS snapshot）
    def snapshot(start_ms, total, concurrency)
      d = snapshot_data
      completed = d[:success] + d[:fail]
      elapsed_sec = (now_ms - start_ms) / 1000.0
      rps = elapsed_sec.positive? ? completed / elapsed_sec : 0
      error_rate = completed.positive? ? d[:fail].to_f / completed * 100 : 0
      avg = 0
      p95 = 0
      unless d[:latencies].empty?
        sorted = d[:latencies].sort
        avg = (sorted.sum.to_f / sorted.length).round
        p95 = sorted[percentile_index(sorted.length, 95)]
      end
      {
        'type' => 'progress', 'completed' => completed, 'total' => total,
        'rps' => round2(rps), 'errorRate' => round2(error_rate),
        'latencyAvg' => avg, 'latencyP95' => p95, 'concurrency' => concurrency,
        'elapsedMs' => now_ms - start_ms
      }
    end

    # 最终结果（对齐 NestJS buildResult）
    def build_result(elapsed_ms, concurrency)
      d = snapshot_data
      total = d[:success] + d[:fail]
      error_rate = total.positive? ? d[:fail].to_f / total * 100 : 0
      stats = compute_stats(d[:latencies])
      rps = elapsed_ms.positive? ? total.to_f / elapsed_ms * 1000 : 0
      {
        'proxyId' => 0, 'proxyName' => '', 'proxyUrl' => '', 'targetUrl' => '', 'mode' => '',
        'durationMs' => elapsed_ms, 'concurrency' => concurrency,
        'totalRequests' => total, 'successCount' => d[:success], 'failCount' => d[:fail],
        'errorRate' => round2(error_rate),
        'latencyMin' => stats[:min], 'latencyAvg' => stats[:avg], 'latencyP50' => stats[:p50],
        'latencyP95' => stats[:p95], 'latencyP99' => stats[:p99], 'latencyMax' => stats[:max],
        'latencyStdDev' => round2(stats[:std_dev]), 'rps' => round2(rps),
        'errorBreakdown' => d[:errors]
      }
    end

    # 阶梯步骤结果（对齐 NestJS buildStepResult）
    def build_step_result(elapsed_ms, concurrency)
      d = snapshot_data
      total = d[:success] + d[:fail]
      error_rate = total.positive? ? d[:fail].to_f / total * 100 : 0
      stats = compute_stats(d[:latencies])
      rps = elapsed_ms.positive? ? total.to_f / elapsed_ms * 1000 : 0
      {
        'concurrency' => concurrency, 'durationMs' => elapsed_ms,
        'totalRequests' => total, 'successCount' => d[:success], 'failCount' => d[:fail],
        'errorRate' => round2(error_rate),
        'latencyAvg' => stats[:avg], 'latencyP50' => stats[:p50], 'latencyP95' => stats[:p95],
        'latencyP99' => stats[:p99], 'latencyMax' => stats[:max],
        'latencyStdDev' => round2(stats[:std_dev]), 'rps' => round2(rps),
        'errorBreakdown' => d[:errors]
      }
    end

    private

    def now_ms = (Process.clock_gettime(Process::CLOCK_MONOTONIC) * 1000).to_i
    def round2(n) = (n * 100).round / 100.0

    def percentile_index(n, p)
      idx = (n * p / 100) - 1
      return 0 if idx.negative?
      return n - 1 if idx >= n

      idx
    end

    def compute_stats(latencies)
      return { min: 0, avg: 0, p50: 0, p95: 0, p99: 0, max: 0, std_dev: 0 } if latencies.empty?

      sorted = latencies.sort
      n = sorted.length
      avg = (sorted.sum.to_f / n).round
      variance = sorted.sum { |v| (v - avg)**2 }.to_f / n
      {
        min: sorted[0], avg: avg,
        p50: sorted[percentile_index(n, 50)], p95: sorted[percentile_index(n, 95)],
        p99: sorted[percentile_index(n, 99)], max: sorted[n - 1],
        std_dev: Math.sqrt(variance)
      }
    end
  end
end
