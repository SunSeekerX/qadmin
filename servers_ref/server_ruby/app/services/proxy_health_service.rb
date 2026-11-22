require 'json'
require 'net/http'
require 'uri'

# 代理健康检查服务：抢 leader 锁定期检查代理可用性 + 写 health_history List(≤50, 7天TTL) + onHealthChanged 回写 DB/Redis/广播
# 逐行对齐 NestJS ProxyHealthService(proxy_health.service.ts)。由 CronScheduler 每分钟 tick 调度（对齐 NestJS @Cron('0 */2 ...')）
#
# 健康检查的 HTTP 探测：HTTP/HTTPS 代理走 Net::HTTP proxy；SOCKS 代理 Ruby 标准库不支持，记为不健康(error)并 knownGap
# 完整的运行态权重/熔断联动（NestJS onHealthChanged 触发慢启动/路由重建）Ruby 不承载流量，仅做 DB isHealthy + Redis configs 同步 + 广播
class ProxyHealthService
  HEALTH_CHECK_URL = 'https://www.google.com'.freeze
  HEALTH_CHECK_TIMEOUT = 10 # 秒
  CRON_NAME = 'proxy.cronCheckAllProxies'.freeze
  CRON_EXPR = '*/2 * * * *'.freeze # 每 2 分钟（对齐 NestJS @Cron('0 */2 * * * *')）

  class << self
    def redis = RedisConn.conn

    def shard_id = ProxyPoolService.shard_id

    # ========== cron 入口（CronScheduler 每分钟调用）==========
    # 到点 + cronEnabled 才抢 leader 锁执行全量检查（跨后端互斥）。对齐 NestJS cronCheckAllProxies
    def tick
      now = Time.now.utc
      return unless CronMatch.matches_minute?(CronMatch.normalize(CRON_EXPR), now)

      cron_check_all_proxies
    end

    # leader election：动态 TTL 基于代理数量，确保锁不会在检查完成前过期。对齐 NestJS cronCheckAllProxies
    def cron_check_all_proxies
      TenantContext.run_ignore { cron_check_all_tenants }
    end

    def cron_check_all_tenants
      proxies = enabled_proxies
      disabled = BizProxyConfig.where(config_key: ProxyPoolService::HEALTH_CONFIG_KEY).filter_map do |row|
        config = ProxyPoolService.send(:parse_json, row.config_json) || {}
        row.tenant_id if config['cronEnabled'] == false
      end
      proxies = proxies.reject { |p| disabled.include?(TenantContext.enabled? ? p.tenant_id : 0) }
      lock_ttl_ms = [proxies.length * HEALTH_CHECK_TIMEOUT * 1000 + 10_000, 30_000].max
      token = "#{shard_id}:#{(Time.now.to_f * 1000).to_i}"
      acquired = redis.set(ProxyRedisKeys::HEALTH_CHECK_LOCK, token, nx: true, px: lock_ttl_ms)
      return unless acquired

      begin
        check_all_proxies(proxies)
      ensure
        redis.eval(ProxyRedisKeys::RELEASE_LOCK_LUA, keys: [ProxyRedisKeys::HEALTH_CHECK_LOCK], argv: [token])
      end
    end

    # 手动触发全量检查（带分布式锁防重复）。对齐 NestJS tryManualCheckAll
    def try_manual_check_all
      proxies = enabled_proxies
      lock_ttl_ms = [proxies.length * HEALTH_CHECK_TIMEOUT * 1000 + 10_000, 30_000].max
      token = "#{shard_id}:manual:#{(Time.now.to_f * 1000).to_i}"
      acquired = redis.set(ProxyRedisKeys::HEALTH_CHECK_LOCK, token, nx: true, px: lock_ttl_ms)
      return false unless acquired

      begin
        check_all_proxies(proxies)
        true
      ensure
        redis.eval(ProxyRedisKeys::RELEASE_LOCK_LUA, keys: [ProxyRedisKeys::HEALTH_CHECK_LOCK], argv: [token])
      end
    end

    # 全量检查（串行，参考实现不追求并发）。对齐 NestJS checkAllProxies
    def check_all_proxies(proxies = nil)
      proxies ||= enabled_proxies
      return if proxies.empty?

      proxies.each do |p|
        TenantContext.run(TenantContext.enabled? ? p.tenant_id : 0) do
          result = check_proxy(p)
          on_health_changed(p.id, result[:healthy])
          begin
            record_health_check(p.id, result)
          rescue StandardError => e
            warn e.full_message
          end
        end
      end
    end

    # 检查单个代理（按 ID）。对齐 NestJS checkProxyById
    def check_proxy_by_id(proxy_id)
      p = BizProxy.where(id: proxy_id).first
      raise BizError.call('NOT_FOUND') if p.nil?

      result = check_proxy(p)
      on_health_changed(proxy_id, result[:healthy])
      record_health_check(proxy_id, result)
      result
    end

    # 批量检查 URL（不需要先创建代理）。对齐 NestJS checkProxyUrls
    def check_proxy_urls(urls)
      urls.map do |url|
        start = Time.now
        begin
          healthy = probe_through_proxy(url)
          { 'url' => url, 'healthy' => healthy, 'latencyMs' => ((Time.now - start) * 1000).to_i }
        rescue StandardError => e
          warn e.full_message
          { 'url' => url, 'healthy' => false, 'latencyMs' => ((Time.now - start) * 1000).to_i, 'error' => e.message }
        end
      end
    end

    # 质量检测：基础连通性(出口IP) + OpenAI/Anthropic/Gemini/Codex 可达性，算分评级。对齐 NestJS checkProxyQuality
    # Ruby 不承载流量，省略 recordResult 运行态统计（knownGap）；探测经代理隧道发 GET/POST
    # SOCKS 代理标准库不支持 -> 各项探测抛错记 fail（与健康检查一致的 knownGap）
    QUALITY_UPSTREAMS = [
      { target: 'openai',    url: 'https://api.openai.com/v1/models',                          method: :get,  allowed: [200, 401] },
      { target: 'anthropic', url: 'https://api.anthropic.com/v1/messages',                     method: :get,  allowed: [401, 405, 400] },
      { target: 'gemini',    url: 'https://generativelanguage.googleapis.com/$discovery/rest', method: :get,  allowed: [200] },
      { target: 'codex',     url: 'https://codex.openai.com/v1/responses',                     method: :post, allowed: [401] }
    ].freeze

    def check_proxy_quality(proxy_id)
      p = BizProxy.where(id: proxy_id).first
      raise BizError.call('NOT_FOUND') if p.nil?

      items = []
      exit_ip = ''
      exit_region = ''
      base_latency_ms = 0

      # 1. 基础连通性（获取出口 IP）
      base = check_quality_target('base_connectivity') do
        ip, region, latency = probe_exit_ip(p.url)
        if ip
          exit_ip = ip
          exit_region = region
          base_latency_ms = latency
          { status: 'pass', httpStatus: 200, latencyMs: latency, message: "出口 IP: #{ip}" }
        else
          { status: 'fail', httpStatus: 0, latencyMs: latency, message: '无法获取出口 IP' }
        end
      end
      items << base

      # 2-5. 上游可达性
      QUALITY_UPSTREAMS.each do |u|
        items << check_quality_target(u[:target]) do
          start = Time.now
          code = quality_request(p.url, u[:url], u[:method])
          judge_upstream(code, ((Time.now - start) * 1000).to_i, u[:allowed])
        end
      end

      score = items.sum { |i| i[:status] == 'warn' ? -10 : (i[:status] == 'fail' ? -22 : 0) } + 100
      score = [score, 0].max
      grade = score >= 90 ? 'A' : score >= 75 ? 'B' : score >= 60 ? 'C' : score >= 40 ? 'D' : 'F'
      pass_count = items.count { |i| i[:status] == 'pass' }
      warn_count = items.count { |i| i[:status] == 'warn' }
      fail_count = items.count { |i| i[:status] == 'fail' }

      {
        proxyId: proxy_id, score: score, grade: grade,
        summary: "通过 #{pass_count} 项，告警 #{warn_count} 项，失败 #{fail_count} 项",
        exitIp: exit_ip, exitRegion: exit_region, baseLatencyMs: base_latency_ms,
        checkedAt: (Time.now.to_f * 1000).to_i, items: items
      }
    end

    # ========== 健康检查历史（Redis List ≤50, 7天TTL）==========

    # 写历史条目。对齐 NestJS recordHealthCheck（LPUSH + LTRIM + EXPIRE）
    def record_health_check(proxy_id, result)
      key = ProxyRedisKeys.health_history(proxy_id)
      req = result[:request]
      entry = {
        'time' => Time.now.utc.strftime('%Y-%m-%dT%H:%M:%S.%LZ'),
        'healthy' => result[:healthy],
        'latencyMs' => result[:latencyMs],
        'statusCode' => result[:statusCode],
        'error' => result[:error],
        'request' => req ? req.merge('proxy' => mask_proxy_url(req['proxy'])) : nil
      }
      redis.pipelined do |pipe|
        pipe.lpush(key, JSON.generate(entry))
        pipe.ltrim(key, 0, ProxyRedisKeys::HEALTH_HISTORY_MAX - 1)
        pipe.expire(key, ProxyRedisKeys::HEALTH_HISTORY_TTL)
      end
    end

    def get_health_history(proxy_id)
      ProxyPoolService.find_by_id(proxy_id)
      redis.lrange(ProxyRedisKeys.health_history(proxy_id), 0, -1).filter_map do |item|
        JSON.parse(item)
      rescue JSON::ParserError => e
        warn e.full_message
        nil
      end
    end

    def clear_health_history(proxy_id)
      ProxyPoolService.find_by_id(proxy_id)
      redis.del(ProxyRedisKeys.health_history(proxy_id))
    end

    # ========== 健康状态变更回写（DB + Redis configs + 广播）==========
    # 对齐 NestJS onHealthChanged：健康→重置失败计数；不健康→失败计数+1，连续>=3 次置 isHealthy=0
    def on_health_changed(proxy_id, healthy)
      p = BizProxy.where(id: proxy_id).first
      return if p.nil?

      now = Time.now.utc
      if healthy
        BizProxy.where(id: proxy_id).update_all(is_healthy: 1, health_check_failures: 0, last_health_check: now, update_time: now)
        if p.is_healthy != 1
          sync_single_proxy_to_redis(proxy_id)
          ProxyPoolService.publish_config_changed
        end
        return
      end

      BizProxy.where(id: proxy_id).update_all(
        health_check_failures: (p.health_check_failures || 0) + 1, last_health_check: now, update_time: now
      )
      failures = (p.health_check_failures || 0) + 1
      if failures >= 3 && p.is_healthy == 1
        BizProxy.where(id: proxy_id).update_all(is_healthy: 0, update_time: now)
        sync_single_proxy_to_redis(proxy_id)
        ProxyPoolService.publish_config_changed
      end
    end

    private

    def enabled_proxies
      BizProxy.where(status: ProxyPoolCore::STATUS_ENABLED).to_a
    end

    # 检查单个代理（构造 request 上下文 + 探测）。对齐 NestJS checkProxy
    def check_proxy(proxy)
      start = Time.now
      request_ctx = { 'url' => HEALTH_CHECK_URL, 'method' => 'HEAD', 'proxy' => proxy.url }
      begin
        healthy = probe_through_proxy(proxy.url)
        latency = ((Time.now - start) * 1000).to_i
        { healthy: healthy, latencyMs: latency, request: request_ctx }
      rescue StandardError => e
        warn e.full_message
        { healthy: false, latencyMs: ((Time.now - start) * 1000).to_i, error: e.message, request: request_ctx }
      end
    end

    # 经代理做一次 HEAD 探测，2xx/3xx 视为健康
    # HTTP/HTTPS 代理：Net::HTTP proxy 隧道；SOCKS 代理：标准库不支持，抛错由 check_proxy 记为不健康（knownGap）
    def probe_through_proxy(proxy_url)
      proxy = URI.parse(proxy_url)
      raise "SOCKS 代理健康检查暂不支持(Ruby 参考实现): #{proxy.scheme}" if proxy.scheme.to_s.start_with?('socks')

      target = URI.parse(HEALTH_CHECK_URL)
      http = Net::HTTP.new(target.host, target.port, proxy.host, proxy.port,
                           proxy.user && URI.decode_www_form_component(proxy.user),
                           proxy.password && URI.decode_www_form_component(proxy.password))
      http.use_ssl = target.scheme == 'https'
      http.open_timeout = HEALTH_CHECK_TIMEOUT
      http.read_timeout = HEALTH_CHECK_TIMEOUT
      res = http.head(target.request_uri)
      code = res.code.to_i
      code >= 200 && code < 400
    end

    # 质量检测单项包装：捕获异常保留耗时，异常即 fail（对齐 NestJS checkQualityTarget）
    def check_quality_target(target)
      start = Time.now
      result = yield
      { target: target }.merge(result)
    rescue StandardError => e
      warn e.full_message
      { target: target, status: 'fail', latencyMs: ((Time.now - start) * 1000).to_i, message: e.message.to_s[0, 200] }
    end

    # 上游状态码判定（对齐 NestJS judgeUpstream）：403 封禁/429 限流/允许码内 2xx pass 余 warn/其它 fail
    def judge_upstream(http_status, latency_ms, allowed)
      return { status: 'fail', httpStatus: http_status, latencyMs: latency_ms, message: 'IP 被封禁' } if http_status == 403
      return { status: 'warn', httpStatus: http_status, latencyMs: latency_ms, message: '被限流 (429)' } if http_status == 429

      if allowed.include?(http_status)
        ok = http_status >= 200 && http_status < 300
        return { status: ok ? 'pass' : 'warn', httpStatus: http_status, latencyMs: latency_ms, message: ok ? '正常' : "可达 (#{http_status})" }
      end
      { status: 'fail', httpStatus: http_status, latencyMs: latency_ms, message: "非预期状态码 #{http_status}" }
    end

    # 经代理获取出口 IP/地区，返回 [ip, region, latencyMs]；失败回退 httpbin，仍失败返回 [nil,'',latency]
    def probe_exit_ip(proxy_url)
      start = Time.now
      begin
        res = quality_http(proxy_url, 'http://ip-api.com/json/?fields=query,country,regionName', :get)
        latency = ((Time.now - start) * 1000).to_i
        if res.code.to_i == 200
          data = JSON.parse(res.body)
          return [data['query'], [data['country'], data['regionName']].compact.join(' / '), latency] if data['query']
        end
      rescue StandardError => e
        warn e.full_message
      end
      start2 = Time.now
      res2 = quality_http(proxy_url, 'https://httpbin.org/ip', :get)
      latency2 = ((Time.now - start) * 1000).to_i + ((Time.now - start2) * 1000).to_i
      if res2.code.to_i == 200
        data2 = JSON.parse(res2.body)
        return [data2['origin'], '', latency2] if data2['origin']
      end
      [nil, '', latency2]
    end

    # 经代理发请求只取状态码（上游可达性探测用）
    def quality_request(proxy_url, target_url, method)
      quality_http(proxy_url, target_url, method).code.to_i
    end

    # 经代理隧道发 GET/POST（质量检测用，10s 超时）。SOCKS 不支持抛错
    def quality_http(proxy_url, target_url, method)
      proxy = URI.parse(proxy_url)
      raise "SOCKS 代理质量检测暂不支持(Ruby 参考实现): #{proxy.scheme}" if proxy.scheme.to_s.start_with?('socks')

      target = URI.parse(target_url)
      http = Net::HTTP.new(target.host, target.port, proxy.host, proxy.port,
                           proxy.user && URI.decode_www_form_component(proxy.user),
                           proxy.password && URI.decode_www_form_component(proxy.password))
      http.use_ssl = target.scheme == 'https'
      http.open_timeout = 10
      http.read_timeout = 10
      if method == :post
        http.post(target.request_uri, '{}', 'content-type' => 'application/json')
      else
        http.get(target.request_uri)
      end
    end

    # 脱敏代理 URL（去凭据）。对齐 NestJS maskProxyUrl
    def mask_proxy_url(url)
      u = URI.parse(url)
      u.user = '***' if u.user
      u.password = '***' if u.password
      u.to_s
    rescue StandardError => e
      warn e.full_message
      url
    end

    # 复用 ProxyPoolService 的私有同步逻辑：从 DB 重建单代理 config 写 Redis
    def sync_single_proxy_to_redis(id)
      ProxyPoolService.send(:sync_single_proxy_to_redis, id)
    end
  end
end
