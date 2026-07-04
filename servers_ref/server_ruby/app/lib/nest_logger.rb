require_relative 'env'

# 统一日志（对齐 llysc/NestJS 与 server_go nest_encoder.go / server_rust pretty_log.rs）：
# [Ruby] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [progname] message
# 时间为业务时区墙钟（Env.biz_timezone）；INFO 映射 "  LOG"（5 字符右对齐）
# WARN 及以上写 stderr，其余写 stdout（容器 entrypoint tee: stdout→app.log / stderr→err.log 并轮转）
# 调用方带上下文用 Rails.logger.info('ctx') { 'msg' }，progname 渲染进 [ctx] 段
class NestLogger < ActiveSupport::Logger
  LEVEL_LABELS = {
    'DEBUG' => 'DEBUG', 'INFO' => '  LOG', 'WARN' => ' WARN',
    'ERROR' => 'ERROR', 'FATAL' => 'FATAL'
  }.freeze

  def initialize
    super($stdout)
    @stderr_logdev = ::Logger::LogDevice.new($stderr)
    self.formatter = proc do |severity, time, progname, msg|
      label = LEVEL_LABELS[severity] || severity.to_s.rjust(5)
      ts = time.getutc.in_time_zone(Env.biz_timezone).strftime('%Y/%m/%d %H:%M:%S')
      "[Ruby] #{Process.pid}  - #{ts}  #{label} [#{progname || 'Rails'}] #{msg2text(msg)}\n"
    end
  end

  # WARN 及以上改写到 stderr，其余走父类默认 stdout（消息解析复刻 ::Logger#add 语义）
  def add(severity, message = nil, progname = nil, &block)
    severity ||= UNKNOWN
    return super if severity < WARN
    return true if severity < level

    if message.nil?
      if block
        message = block.call
      else
        message = progname
        progname = @progname
      end
    end
    @stderr_logdev.write(formatter.call(format_severity(severity), Time.now, progname, message))
    true
  end

  private

  # 复刻 ::Logger::Formatter#msg2str：异常渲染为 message (类名) + 堆栈
  def msg2text(msg)
    case msg
    when ::String then msg
    when ::Exception then "#{msg.message} (#{msg.class})\n#{(msg.backtrace || []).join("\n")}"
    else msg.inspect
    end
  end
end
