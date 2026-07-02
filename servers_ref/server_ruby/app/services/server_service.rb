require 'etc'
require 'socket'

# 服务监控服务：CPU/内存/磁盘/进程信息。逐行对齐 NestJS ServerService(mon_server.service.ts)
# Linux 优先读 /proc + cgroup v2（容器视角），非 Linux/读不到时降级（部分字段空）
# 纯只读系统自省，不引第三方依赖（标准库 + /proc + df 命令）
class ServerService
  class << self
    # 容器 CPU 采样基线（两次 cgroup cpu.stat 差值算使用率）
    @last_cpu_sample = nil

    # ========== CPU ==========

    # 容器内优先 cgroup 配额视角，降级整机 /proc/stat
    def get_cpu
      cg = read_cgroup_cpu
      if cg
        now = (Time.now.to_f * 1000).to_i
        used = 0.0
        sys = 0.0
        if @last_cpu_sample && now > @last_cpu_sample[:ts]
          denom = (now - @last_cpu_sample[:ts]) * 1000.0 * cg[:quota_cores]
          if denom > 0
            used = [[(cg[:user_usec] - @last_cpu_sample[:user_usec]) / denom * 100, 0].max, 100].min
            sys = [[(cg[:system_usec] - @last_cpu_sample[:system_usec]) / denom * 100, 0].max, 100].min
          end
        end
        @last_cpu_sample = { ts: now, user_usec: cg[:user_usec], system_usec: cg[:system_usec] }
        cores = (cg[:quota_cores] * 10).round / 10.0
        return {
          'brand' => cpu_brand, 'cpuNum' => cores, 'physicalCores' => cores,
          'used' => format('%.2f', used), 'sys' => format('%.2f', sys),
          'free' => format('%.2f', [0, 100 - used - sys].max), 'scope' => 'container'
        }
      end
      host_cpu
    end

    # 整机 CPU：两次读 /proc/stat 差值算使用率
    def host_cpu
      s1 = read_proc_stat
      if s1
        sleep 0.2
        s2 = read_proc_stat
        total_d = s2[:total] - s1[:total]
        user_d = s2[:user] - s1[:user]
        sys_d = s2[:system] - s1[:system]
        used = total_d > 0 ? user_d.to_f / total_d * 100 : 0.0
        sys = total_d > 0 ? sys_d.to_f / total_d * 100 : 0.0
        cores = Etc.nprocessors
        return {
          'brand' => cpu_brand, 'cpuNum' => cores, 'physicalCores' => cores,
          'used' => format('%.2f', used), 'sys' => format('%.2f', sys),
          'free' => format('%.2f', [0, 100 - used - sys].max), 'scope' => 'host'
        }
      end
      cores = Etc.nprocessors
      { 'brand' => cpu_brand, 'cpuNum' => cores, 'physicalCores' => cores,
        'used' => '0.00', 'sys' => '0.00', 'free' => '100.00', 'scope' => 'host' }
    end

    # ========== 内存 ==========

    # 容器内优先 cgroup，降级整机 /proc/meminfo
    def get_mem
      cg = read_cgroup_memory
      if cg
        total = cg[:limit] / 1_073_741_824.0
        used = cg[:used] / 1_073_741_824.0
        return {
          'total' => format('%.2f', total), 'used' => format('%.2f', used),
          'free' => format('%.2f', total - used),
          'usage' => total > 0 ? format('%.2f', used / total * 100) : '0.00',
          'scope' => 'container'
        }
      end
      mi = read_meminfo
      total = mi[:total] / 1_073_741_824.0
      used = (mi[:total] - mi[:available]) / 1_073_741_824.0
      {
        'total' => format('%.2f', total), 'used' => format('%.2f', used),
        'free' => format('%.2f', mi[:available] / 1_073_741_824.0),
        'usage' => total > 0 ? format('%.2f', used / total * 100) : '0.00',
        'scope' => 'host'
      }
    end

    # ========== 系统信息 ==========

    def get_sys
      uname = `uname -m 2>/dev/null`.strip
      {
        'computerName' => Socket.gethostname,
        'osName' => RbConfig::CONFIG['host_os'],
        'computerIp' => local_ip,
        'osArch' => uname.empty? ? (RbConfig::CONFIG['host_cpu'] || '') : uname
      }
    end

    # ========== 磁盘 ==========

    # df -kP 解析真实文件系统；解析失败返回空数组
    def get_sys_files
      real_fs = %w[ext4 ext3 ext2 xfs btrfs ntfs vfat fat32 apfs hfs hfsplus zfs ufs jfs reiserfs f2fs exfat]
      out = `df -kPT 2>/dev/null`
      lines = out.lines[1..] || []
      files = []
      lines.each do |line|
        cols = line.split(/\s+/)
        next if cols.length < 7

        fs = cols[0]
        type = cols[1].downcase
        next unless real_fs.include?(type)

        total = cols[2].to_i * 1024
        used = cols[3].to_i * 1024
        usage = cols[5].to_s.sub('%', '').to_f
        mount = cols[6]
        files << {
          'dirName' => fs, 'sysTypeName' => cols[1], 'typeName' => mount,
          'total' => format('%.2f', total / 1_073_741_824.0),
          'free' => format('%.2f', (total - used) / 1_073_741_824.0),
          'used' => format('%.2f', used / 1_073_741_824.0),
          'usage' => format('%.2f', usage)
        }
      end
      files.sort_by { |f| f['dirName'] }
    end

    # ========== 进程信息 ==========

    def get_node
      uptime = process_uptime_secs
      days = uptime / 86_400
      hours = (uptime % 86_400) / 3600
      minutes = (uptime % 3600) / 60
      {
        'title' => 'Ruby/Puma',
        'version' => RUBY_VERSION,
        'uptime' => "#{days}天#{hours}小时#{minutes}分钟",
        'execPath' => RbConfig.ruby,
        'cwd' => Dir.pwd,
        'argv' => $PROGRAM_NAME,
        'loadAvg' => load_avg
      }
    end

    private

    def cpu_brand
      @cpu_brand ||= begin
        line = File.readlines('/proc/cpuinfo').find { |l| l.start_with?('model name') }
        line ? line.split(':', 2)[1].strip : 'Unknown'
      rescue StandardError
        'Unknown'
      end
    end

    # 读容器 cgroup v2 内存（used 扣可回收缓存，与 docker stats 口径对齐）；非容器/无限制返回 nil
    def read_cgroup_memory
      max_raw = File.read('/sys/fs/cgroup/memory.max').strip
      return nil if max_raw == 'max'

      limit = max_raw.to_i
      current = File.read('/sys/fs/cgroup/memory.current').strip.to_i
      return nil if limit <= 0

      inactive_file = 0
      m = File.read('/sys/fs/cgroup/memory.stat').match(/^inactive_file (\d+)/)
      inactive_file = m[1].to_i if m
      { used: [0, current - inactive_file].max, limit: limit }
    rescue StandardError
      nil
    end

    # 读容器 cgroup v2 CPU 配额核数与累计 user/system 时间；非容器返回 nil
    def read_cgroup_cpu
      quota_str, period_str = File.read('/sys/fs/cgroup/cpu.max').strip.split(/\s+/)
      quota_cores = Etc.nprocessors.to_f
      if quota_str != 'max'
        quota = quota_str.to_f
        period = period_str.to_f
        quota_cores = quota / period if period > 0 && quota > 0
      end
      stat = File.read('/sys/fs/cgroup/cpu.stat')
      user_usec = stat.match(/^user_usec (\d+)/)&.[](1)&.to_i
      system_usec = stat.match(/^system_usec (\d+)/)&.[](1)&.to_i
      return nil if user_usec.nil? || system_usec.nil?

      { quota_cores: quota_cores, user_usec: user_usec, system_usec: system_usec }
    rescue StandardError
      nil
    end

    # 读 /proc/stat 第一行 cpu 累计时间
    def read_proc_stat
      line = File.readlines('/proc/stat').first
      return nil unless line&.start_with?('cpu ')

      vals = line.split(/\s+/)[1..].map(&:to_i)
      user = vals[0] + vals[1]
      system = vals[2]
      { total: vals.sum, user: user, system: system }
    rescue StandardError
      nil
    end

    # 读 /proc/meminfo（kB → bytes）
    def read_meminfo
      info = {}
      File.readlines('/proc/meminfo').each do |line|
        k, v = line.split(':', 2)
        info[k] = v.strip.split(/\s+/).first.to_i * 1024 if v
      end
      { total: info['MemTotal'] || 0, available: info['MemAvailable'] || info['MemFree'] || 0 }
    rescue StandardError
      { total: 0, available: 0 }
    end

    # 进程启动以来秒数（读自身 /proc/self/stat starttime；降级 0）
    def process_uptime_secs
      stat = File.read('/proc/self/stat')
      # 第 22 字段 starttime（时钟滴答），跳过 comm 括号干扰
      after = stat.split(') ').last
      fields = after.split(/\s+/)
      starttime_ticks = fields[19].to_i # (22-1) - 2(pid+comm已去)
      hz = 100.0 # CLK_TCK 通常 100
      uptime = File.read('/proc/uptime').split(/\s+/).first.to_f
      (uptime - starttime_ticks / hz).to_i
    rescue StandardError
      0
    end

    def load_avg
      File.read('/proc/loadavg').split(/\s+/)[0, 3].map(&:to_f)
    rescue StandardError
      [0.0, 0.0, 0.0]
    end

    def local_ip
      Socket.ip_address_list.find { |a| a.ipv4? && !a.ipv4_loopback? }&.ip_address || '127.0.0.1'
    rescue StandardError
      '127.0.0.1'
    end
  end
end
