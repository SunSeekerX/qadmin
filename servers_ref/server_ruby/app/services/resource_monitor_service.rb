require 'json'

# 资源监控服务：表大小快照（6h cron）+ Redis 内存采样（1h cron）+ 查询
# 逐行对齐 NestJS MonResourceMonitorService(mon_resource_monitor.service.ts) / Go CollectTableSizes/CollectRedisMemory
# 采集由 CronScheduler 每分钟 tick 调用（cron 时刻匹配 + trackWithLock 分布式锁去重，跨后端只执行一次）
class ResourceMonitorService
  RETENTION_DAYS = 30
  TRACK_LOCK_TTL_MS = 120_000  # 对齐 NestJS trackWithLock(..., 120_000)
  SAMPLE_SIZE = 2000
  TOP_N = 50

  # 内置采集任务：name + 标准 5 段 cron（按业务时区触发，对齐 NestJS @Cron）
  TASKS = [
    { name: 'resource.collectTableSizes', cron: '15 */6 * * *' },
    { name: 'resource.collectRedisMemory', cron: '30 * * * *' }
  ].freeze

  class << self
    def redis = RedisConn.conn

    def conn = ActiveRecord::Base.connection

    # ========== cron 入口（CronScheduler 每分钟调用）==========
    # 到点的任务抢 tracker 锁，抢到才采集（跨后端互斥），禁用任务全端跳过
    def tick
      now = Time.now.utc
      TASKS.each do |task|
        next unless CronMatch.matches_minute?(CronMatch.normalize(task[:cron]), now)
        next if redis.sismember(RedisKeys::CRON_TRACKER_DISABLED, task[:name])

        run_with_lock(task[:name]) { dispatch(task[:name]) }
      end
    end

    # ========== 表大小采集 ==========
    def collect_table_sizes
      rows = conn.exec_query('SHOW TABLE STATUS').to_a
      now = Time.now.utc
      snapshots = rows.map do |r|
        {
          snapshot_at: now, table_name: r['Name'], table_rows: (r['Rows'] || 0).to_i,
          data_size_mb: ((r['Data_length'] || 0).to_f / 1024 / 1024).round(2),
          index_size_mb: ((r['Index_length'] || 0).to_f / 1024 / 1024).round(2)
        }
      end
      SysTableSizeSnapshot.insert_all(snapshots) unless snapshots.empty?
      SysTableSizeSnapshot.where('snapshot_at < ?', now - RETENTION_DAYS * 86_400).delete_all
    end

    # 最新快照
    def get_latest_table_sizes
      max_at = SysTableSizeSnapshot.maximum(:snapshot_at)
      return [] if max_at.nil?

      SysTableSizeSnapshot.where(snapshot_at: max_at).order(data_size_mb: :desc).map { |s| snapshot_row(s) }
    end

    # 指定表趋势
    def get_table_size_trend(table_name, days = 7)
      cutoff = Time.now.utc - days * 86_400
      SysTableSizeSnapshot.where('table_name = ? AND snapshot_at > ?', table_name, cutoff)
                          .order(snapshot_at: :asc).map { |s| snapshot_row(s) }
    end

    # ========== Redis 内存采集 ==========
    def collect_redis_memory
      info = parse_info(redis.info('memory'))
      dbsize = redis.dbsize
      used_memory = info['used_memory'].to_i
      used_memory_human = info['used_memory_human'] || '0B'

      key_sizes = []
      cursor = '0'
      scanned = 0
      loop do
        cursor, keys = redis.scan(cursor, count: 200)
        if keys.any?
          batch = keys.first([keys.length, SAMPLE_SIZE - scanned].min)
          results = redis.pipelined do |p|
            batch.each do |k|
              p.call('MEMORY', 'USAGE', k)
              p.type(k)
              p.ttl(k)
            end
          end
          batch.each_with_index do |k, i|
            key_sizes << {
              'key' => k, 'bytes' => results[i * 3].to_i,
              'type' => results[i * 3 + 1].to_s, 'ttl' => results[i * 3 + 2].to_i
            }
          end
          scanned += batch.length
        end
        break if cursor == '0' || scanned >= SAMPLE_SIZE
      end

      key_sizes.sort_by! { |k| -k['bytes'] }
      top_keys = key_sizes.first(TOP_N)

      prefix_map = {}
      key_sizes.each do |k|
        parts = k['key'].split(':')
        prefix = parts.length >= 2 ? parts[0, 2].join(':') : parts[0]
        e = prefix_map[prefix] ||= { 'count' => 0, 'totalBytes' => 0 }
        e['count'] += 1
        e['totalBytes'] += k['bytes']
      end
      prefix_stats = prefix_map.map { |prefix, v| { 'prefix' => prefix }.merge(v) }
                               .sort_by { |s| -s['totalBytes'] }.first(30)

      snapshot = {
        'snapshotAt' => Time.now.utc.iso8601, 'totalKeys' => dbsize,
        'usedMemory' => used_memory, 'usedMemoryHuman' => used_memory_human,
        'sampledKeys' => scanned, 'topKeys' => top_keys, 'prefixStats' => prefix_stats
      }
      redis.lpush(RedisKeys::REDIS_MEM_SNAPSHOT, snapshot.to_json)
      redis.ltrim(RedisKeys::REDIS_MEM_SNAPSHOT, 0, RedisKeys::MEM_SNAPSHOT_MAX - 1)
    end

    # 最新 Redis 内存快照
    def get_latest_redis_memory
      raw = redis.lindex(RedisKeys::REDIS_MEM_SNAPSHOT, 0)
      raw ? JSON.parse(raw) : nil
    end

    # Redis 内存历史（仅汇总，不含 topKeys 详情）
    def get_redis_memory_history(limit = 24)
      redis.lrange(RedisKeys::REDIS_MEM_SNAPSHOT, 0, limit - 1).map do |r|
        d = JSON.parse(r)
        { 'snapshotAt' => d['snapshotAt'], 'totalKeys' => d['totalKeys'], 'usedMemory' => d['usedMemory'],
          'usedMemoryHuman' => d['usedMemoryHuman'], 'sampledKeys' => d['sampledKeys'] }
      end
    end

    private

    def dispatch(name)
      case name
      when 'resource.collectTableSizes' then collect_table_sizes
      when 'resource.collectRedisMemory' then collect_redis_memory
      end
    end

    # trackWithLock：抢 tracker 锁执行 + 上报 last_runs/failures（对齐 NestJS track 语义）
    def run_with_lock(name)
      lock_key = RedisKeys.cron_tracker_lock(name)
      token = CronLock.try_acquire(lock_key, TRACK_LOCK_TTL_MS)
      return if token.nil? # 他端已执行

      started = Time.now.utc
      err = nil
      begin
        yield
      rescue StandardError => e
        warn e.full_message
        err = e
      ensure
        record_run(name, started, err)
        CronLock.release(lock_key, token)
      end
    end

    # 上报 tracker 状态（last_runs + failures），形状对齐 NestJS LastRun
    def record_run(name, started_at, err)
      last_run = {
        at: started_at.strftime('%Y-%m-%dT%H:%M:%S.%LZ'),
        durationMs: ((Time.now.utc - started_at) * 1000).to_i,
        success: err.nil?
      }
      last_run[:error] = err.message.to_s if err
      redis.hset(RedisKeys::CRON_TRACKER_LAST_RUNS, name, last_run.to_json)
      if err.nil?
        redis.hset(RedisKeys::CRON_TRACKER_FAILURES, name, '0')
      else
        redis.hincrby(RedisKeys::CRON_TRACKER_FAILURES, name, 1)
      end
    rescue StandardError => e
      warn e.full_message
    end

    def snapshot_row(s)
      {
        'id' => s.id, 'snapshotAt' => s.snapshot_at, 'tableName' => s.table_name,
        'tableRows' => s.table_rows, 'dataSizeMb' => s.data_size_mb, 'indexSizeMb' => s.index_size_mb
      }
    end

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
