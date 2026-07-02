require 'json'
require 'securerandom'
require 'socket'
require 'time'

# 性能诊断服务：实时运行指标 + AI 诊断报告 + 诊断 Key 管理 + Redis 慢日志
# 逐行对齐 NestJS MonDiagnosticsService(mon_diagnostics.service.ts)
# 注意：ruby 不在 PROFILEABLE_LANGS（cpu-profile 真采样是 V8/pprof 专属），本端仅提供 report/realtime
class DiagnosticsService
  DIAG_KEY_CONFIG = 'mon_diag_api_key'.freeze

  class << self
    def redis = RedisConn.conn

    # ========== 实时运行指标（1 秒窗口实测）==========
    # 进程 CPU 用 /proc/self/stat utime+stime 两次采样差值；ruby 无事件循环 ELU 固定 null
    def get_realtime_stats
      cpu_start = read_process_cpu_micros
      t0 = (Time.now.to_f * 1000).to_i
      sleep 1
      cpu_end = read_process_cpu_micros
      elapsed = (Time.now.to_f * 1000).to_i - t0
      cpu_percent = elapsed.positive? ? ((cpu_end - cpu_start) / 1000.0 / elapsed * 1000).round / 10.0 : 0.0
      {
        'workerId' => worker_id,
        'pid' => Process.pid,
        'uptimeSec' => ServerService.send(:process_uptime_secs),
        'cpuPercent' => cpu_percent,
        'eventLoopUtilization' => nil,
        'memory' => process_memory
      }
    end

    # ========== 进程指标（dashboard process 卡片）==========
    def process_metrics
      {
        'workerId' => worker_id,
        'pid' => Process.pid,
        'uptimeSec' => ServerService.send(:process_uptime_secs),
        'memory' => process_memory
      }
    end

    # ========== Redis 慢日志 ==========
    def get_redis_slow_log(count)
      raw = redis.slowlog('get', count)
      raw.map do |entry|
        {
          'id' => entry[0], 'timestamp' => entry[1], 'durationUs' => entry[2],
          'command' => entry[3].is_a?(Array) ? entry[3].join(' ') : entry[3].to_s
        }
      end
    rescue StandardError => e
      warn e.full_message
      []
    end

    # ========== AI 诊断报告（一次拿全）==========
    def get_ai_report
      {
        'generatedAt' => Time.now.utc.iso8601,
        'realtime' => get_realtime_stats,
        'metrics' => process_metrics,
        'slowQueries' => [],
        'redisSlowLog' => get_redis_slow_log(20),
        'hint' => 'cpuPercent/eventLoopUtilization 异常时，NestJS 可继续用 cpu-profile?seconds=10 采样定位函数级热点；Ruby 当前仅提供 report/realtime。'
      }
    end

    # ========== AI 诊断 Key ==========
    def get_diag_key
      row = SysConfig.where(config_key: DIAG_KEY_CONFIG).first
      v = row&.config_value
      v.to_s.empty? ? nil : v
    end

    def regenerate_diag_key(user_name)
      key = "diag_#{SecureRandom.hex(24)}"
      now = Time.now.utc
      existing = SysConfig.where(config_key: DIAG_KEY_CONFIG).first
      if existing
        SysConfig.where(config_key: DIAG_KEY_CONFIG).update_all(config_value: key, update_by: user_name, update_time: now)
      else
        SysConfig.new(
          config_name: 'AI 诊断接口访问 Key', config_key: DIAG_KEY_CONFIG, config_value: key,
          config_type: 'Y', create_by: user_name, update_by: user_name,
          create_time: now, update_time: now, remark: '持有者可免登录访问 /api/monitor/diag/*'
        ).save!
      end
      redis.del(RedisKeys.sys_config(DIAG_KEY_CONFIG))
      key
    end

    # 公开通道断言：未开启 → 404（不暴露端点存在）；Key 无效/未配置 → 401
    def assert_diag_key!(key)
      raise ApiException.new('接口不存在', 404) unless Env.mon_diag_public_enabled?

      expected = get_diag_key
      raise ApiException.new('诊断 Key 无效或未配置', 401) if expected.nil? || key.nil? || key != expected
    end

    private

    def worker_id
      @worker_id ||= "ruby_#{ENV['HOSTNAME'] || ENV['COMPUTERNAME'] || Socket.gethostname}_#{Process.pid}"
    end

    # 读自身 /proc/self/stat utime+stime（时钟滴答）→ 微秒
    def read_process_cpu_micros
      stat = File.read('/proc/self/stat')
      fields = stat.split(') ').last.split(/\s+/)
      utime = fields[11].to_i # 14-1-2
      stime = fields[12].to_i
      (utime + stime) * (1_000_000 / 100) # CLK_TCK=100 → 每滴答 10ms = 10000us
    rescue StandardError
      0
    end

    def process_memory
      rss = read_rss_bytes
      { 'rss' => rss, 'heapUsed' => rss, 'heapTotal' => rss, 'external' => 0 }
    end

    # 读 /proc/self/statm RSS（页数 × page size）
    def read_rss_bytes
      pages = File.read('/proc/self/statm').split(/\s+/)[1].to_i
      pages * 4096
    rescue StandardError
      0
    end
  end
end
