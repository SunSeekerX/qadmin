require 'active_support/time'

# Cron 表达式匹配（标准 5 段，分钟粒度）。逐字对齐 NestJS normalizeCron/isDueAt + Go cron_match.go
# 进程恒 UTC，按业务时区墙钟判定到点（与 NestJS CronExpressionParser tz: bizTimezone 一致）
module CronMatch
  module_function

  # 业务时区（IANA 名），用于把 UTC 时刻换算为墙钟判定 cron
  def biz_zone = @biz_zone ||= ActiveSupport::TimeZone[Env.biz_timezone] || ActiveSupport::TimeZone['UTC']

  # Quartz 6/7 段去秒段取标准 5 段；'?' 换 '*'（对齐 NestJS normalizeCron）
  def normalize(expr)
    parts = expr.to_s.strip.split(/\s+/)
    five = parts.length >= 6 ? parts[1, 5] : parts
    five.map { |p| p == '?' ? '*' : p }.join(' ')
  end

  # 标准 5 段在给定 UTC 时刻（按业务时区墙钟）是否到点
  # dom/dow 都受限时取并集，否则取交集（Vixie cron 标准，对齐 cron-parser）
  def matches_minute?(expr5, utc_time)
    fields = expr5.split(/\s+/)
    return false unless fields.length == 5

    lt = utc_time.in_time_zone(biz_zone)
    return false unless match_field(fields[0], lt.min, 0, 59)
    return false unless match_field(fields[1], lt.hour, 0, 23)
    return false unless match_field(fields[3], lt.month, 1, 12)

    dom_field = fields[2]
    dow_field = fields[4]
    dom_ok = match_field(dom_field, lt.day, 1, 31)
    dow_ok = match_dow(dow_field, lt.wday)
    if dom_field != '*' && dow_field != '*'
      dom_ok || dow_ok
    else
      dom_ok && dow_ok
    end
  end

  # * / a / a-b / */n / a-b/n / 逗号列表
  def match_field(field, value, min, max)
    return true if field == '*'

    field.split(',').any? { |part| match_range(part, value, min, max) }
  end

  def match_range(part, value, min, max)
    step = 1
    range_part = part
    if (idx = part.index('/'))
      s = part[(idx + 1)..].to_i
      return false if s <= 0

      step = s
      range_part = part[0...idx]
    end
    lo = min
    hi = max
    if range_part == '*'
      # */n：全域按步长
    elsif range_part.include?('-')
      dash = range_part.index('-')
      lo = range_part[0...dash].to_i
      hi = range_part[(dash + 1)..].to_i
    else
      v = range_part.to_i
      # 单值无步长精确匹配；带步长（如 5/15）从 v 起按步长到 max
      return v == value if step == 1

      lo = v
    end
    return false if value < lo || value > hi

    (value - lo) % step == 0
  end

  # 周几匹配，7 与 0 都表示周日（wday 范围 0-6，周日=0）
  def match_dow(field, dow)
    return true if field == '*'
    return true if match_field(field, dow, 0, 7)

    dow == 0 && match_field(field, 7, 0, 7)
  end
end
