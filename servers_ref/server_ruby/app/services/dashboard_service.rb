require 'json'

# 仪表盘服务：MySQL 状态 + Redis 状态。逐行对齐 NestJS MonDashboardService(mon_dashboard.service.ts)
# 进程指标/集群指标/CH 概览由 controller 聚合（复用 ServerService/WorkerQueryService/ClickhouseService）
class DashboardService
  class << self
    def redis = RedisConn.conn

    def conn = ActiveRecord::Base.connection

    # MySQL 状态
    def get_mysql_status
      version = conn.select_value('SELECT VERSION()').to_s
      uptime_seconds = status_value("SHOW STATUS LIKE 'Uptime'").to_i
      connections = status_value("SHOW STATUS LIKE 'Threads_connected'").to_i
      max_connections = variable_value("SHOW VARIABLES LIKE 'max_connections'").to_i
      threads_running = status_value("SHOW STATUS LIKE 'Threads_running'").to_i
      queries = status_value("SHOW STATUS LIKE 'Questions'").to_i
      slow_queries = status_value("SHOW STATUS LIKE 'Slow_queries'").to_i
      table_count = conn.select_value(
        'SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()'
      ).to_i

      days = uptime_seconds / 86_400
      hours = (uptime_seconds % 86_400) / 3600
      minutes = (uptime_seconds % 3600) / 60
      {
        'version' => version.empty? ? 'Unknown' : version,
        'uptime' => "#{days}天#{hours}小时#{minutes}分钟",
        'uptimeSeconds' => uptime_seconds,
        'connections' => connections, 'maxConnections' => max_connections,
        'threadsRunning' => threads_running, 'queries' => queries,
        'slowQueries' => slow_queries, 'tableCount' => table_count
      }
    end

    # Redis 状态（精选展示字段）
    def get_redis_info
      info = parse_info(redis.info)
      {
        'dbSize' => redis.dbsize,
        'commandStats' => [
          { 'name' => '命中成功', 'value' => info['keyspace_hits'].to_i },
          { 'name' => '命中失败', 'value' => info['keyspace_misses'].to_i }
        ],
        'info' => {
          'redis_version' => info['redis_version'], 'redis_mode' => info['redis_mode'],
          'tcp_port' => info['tcp_port'], 'connected_clients' => info['connected_clients'],
          'uptime_in_days' => info['uptime_in_days'], 'used_memory_human' => info['used_memory_human'],
          'used_cpu_user_children' => info['used_cpu_user_children'],
          'maxmemory_human' => info['maxmemory_human'] || '0B', 'aof_enabled' => info['aof_enabled'],
          'rdb_last_bgsave_status' => info['rdb_last_bgsave_status'],
          'instantaneous_input_kbps' => info['instantaneous_input_kbps'],
          'instantaneous_output_kbps' => info['instantaneous_output_kbps']
        }
      }
    end

    private

    # SHOW STATUS/VARIABLES 返回 [{Variable_name, Value}]，取 Value
    def status_value(sql)
      row = conn.exec_query(sql).first
      row ? row['Value'] : nil
    end
    alias variable_value status_value

    def parse_info(info)
      result = {}
      if info.is_a?(Hash)
        info.each { |k, v| result[k.to_s] = v.to_s }
        return result
      end
      info.to_s.each_line do |line|
        trimmed = line.strip
        next if trimmed.empty? || trimmed.start_with?('#')

        idx = trimmed.index(':')
        next if idx.nil?

        result[trimmed[0...idx]] = trimmed[(idx + 1)..]
      end
      result
    end
  end
end
