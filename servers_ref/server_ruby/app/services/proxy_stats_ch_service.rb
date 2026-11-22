require 'json'

# 代理 ClickHouse 统计服务（弱依赖）：切换日志/延迟趋势/per-context 统计/仪表盘聚合
# 逐字对齐 NestJS ProxyStatsChService(proxy_stats_ch.service.ts) 的查询面
#
# CH 不可用 → ClickhouseService.query 抛 ApiException(503)，本端不兜底直接上抛（弱依赖降级，不阻塞、不参与业务决策）
# 写入面（insertRequestLogs/insertSwitchLogs）：Ruby 不承载代理转发流量、无运行态 ring buffer，记 knownGap，仅实现查询
# CH 查询参数化（{name:Type} + param_<name>，复用 ClickhouseService 的 CH 原生防注入），时间桶/区间映射逐字对齐 NestJS
class ProxyStatsChService
  class << self
    # ========== 区间 / 时间桶映射（对齐 NestJS resolveTimeRange / resolveTimeBucket）==========

    TIME_RANGE_MAP = { '1h' => '1 HOUR', '6h' => '6 HOUR', '24h' => '24 HOUR', '7d' => '7 DAY', '30d' => '30 DAY' }.freeze

    def resolve_time_range(time_range) = TIME_RANGE_MAP[time_range] || '1 HOUR'

    # 1h/6h → 分钟, 24h → 5分钟, 7d/30d → 小时
    def resolve_time_bucket(time_range)
      return 'toStartOfHour(event_time)' if %w[7d 30d].include?(time_range)
      return 'toStartOfFiveMinutes(event_time)' if time_range == '24h'

      'toStartOfMinute(event_time)'
    end

    # ========== 仪表盘（综合数据）。对齐 NestJS queryDashboard ==========

    def query_dashboard(time_range)
      interval = resolve_time_range(time_range)
      {
        'errorStats' => query_error_stats(interval),
        'latencyTrend' => query_latency_trend_global(interval, time_range),
        'trafficDist' => query_traffic_dist(interval),
        'summary' => query_summary(interval)
      }
    end

    # ========== 单代理延迟趋势。对齐 NestJS queryLatencyTrend ==========

    def query_latency_trend(proxy_id, time_range, context_key = nil)
      interval = resolve_time_range(time_range)
      bucket = resolve_time_bucket(time_range)
      ctx_filter = (context_key && !context_key.empty?) ? 'AND context_key = {contextKey:String}' : ''
      params = { proxyId: proxy_id }
      params[:contextKey] = context_key if context_key && !context_key.empty?
      query(<<~SQL, **params)
        SELECT #{bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95,
          quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors
        FROM biz_proxy_request_log
        WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL #{interval} #{ctx_filter}
        GROUP BY minute ORDER BY minute
      SQL
    end

    # ========== 单代理 per-context 历史统计。对齐 NestJS queryContextHistory ==========

    def query_context_history(proxy_id, time_range)
      interval = resolve_time_range(time_range)
      query(<<~SQL, proxyId: proxy_id)
        SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate,
          avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors
        FROM biz_proxy_request_log
        WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL #{interval}
        GROUP BY context_key
      SQL
    end

    # ========== 切换日志（分页）。对齐 NestJS querySwitchLogs ==========

    def query_switch_logs(proxy_id: nil, switch_source: nil, context_key: nil, limit: 50, offset: 0)
      conditions = ['1 = 1']
      params = { limit: limit, offset: offset }
      if proxy_id
        conditions << '(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})'
        params[:proxyId] = proxy_id
      end
      if switch_source && !switch_source.empty?
        conditions << 'switch_source = {switchSource:String}'
        params[:switchSource] = switch_source
      end
      if context_key && !context_key.empty?
        conditions << 'context_key = {contextKey:String}'
        params[:contextKey] = context_key
      end
      where = conditions.join(' AND ')
      rows = query(<<~SQL, **params)
        SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source,
          channel_id, channel_key_id, reason, detail
        FROM biz_proxy_switch_log WHERE #{where}
        ORDER BY event_time DESC LIMIT {limit:UInt32} OFFSET {offset:UInt32}
      SQL
      count_rows = query("SELECT count() AS cnt FROM biz_proxy_switch_log WHERE #{where}", **params)
      { 'rows' => rows, 'total' => count_rows.first&.dig('cnt').to_i }
    end

    private

    def query(sql, **params)
      if TenantContext.enabled? && !TenantContext.ignore?
        sql = sql.gsub('WHERE ', 'WHERE tenant_id = {tenantId:UInt32} AND ')
        params[:tenantId] = BizProxy.current_tenant_id
      end
      ClickhouseService.send(:query, sql, **params)
    end

    def query_error_stats(interval)
      by_proxy = query(<<~SQL)
        SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log
        WHERE event_time >= now() - INTERVAL #{interval} AND success = 0
        GROUP BY proxy_id, error_type ORDER BY proxy_id
      SQL
      by_context = query(<<~SQL)
        SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log
        WHERE event_time >= now() - INTERVAL #{interval} AND success = 0
        GROUP BY context_key, error_type ORDER BY context_key
      SQL
      { 'byProxy' => by_proxy, 'byContext' => by_context }
    end

    def query_latency_trend_global(interval, time_range)
      bucket = resolve_time_bucket(time_range)
      query(<<~SQL)
        SELECT #{bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95,
          quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors
        FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL #{interval}
        GROUP BY minute ORDER BY minute
      SQL
    end

    def query_traffic_dist(interval)
      query(<<~SQL)
        SELECT proxy_id, count() AS requests FROM biz_proxy_request_log
        WHERE event_time >= now() - INTERVAL #{interval}
        GROUP BY proxy_id ORDER BY requests DESC
      SQL
    end

    def query_summary(interval)
      rows = query(<<~SQL)
        SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency
        FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL #{interval}
      SQL
      rows.first || { 'total' => '0', 'success' => '0', 'avg_latency' => '0' }
    end
  end
end
