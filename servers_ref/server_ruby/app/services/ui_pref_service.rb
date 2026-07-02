require 'json'

# 后台用户界面偏好服务（分页挡位记忆）。逐字对齐 NestJS SysUiPrefService
# 单表 sys_ui_pref（user_id 唯一），登录用户存 DB 跨设备生效，无租户隔离
class UiPrefService
  class << self
    # 解析 config 表里的分页挡位 JSON 数组（系统边界：解析失败/非法返回 nil，前端用默认挡位兜底）
    def parse_page_sizes(config_value)
      parsed = JSON.parse(config_value.to_s)
      return parsed if parsed.is_a?(Array) && !parsed.empty? && parsed.all? { |n| n.is_a?(Integer) && n.positive? }

      nil
    rescue JSON::ParserError => e
      warn e.full_message
      nil
    end

    # 读取用户分页偏好映射 {位置key: pageSize}
    def get_pagination(user_id)
      row = SysUiPref.where(user_id: user_id).first
      return {} if row.nil? || row.pagination.nil?

      JSON.parse(row.pagination)
    rescue JSON::ParserError => e
      warn e.full_message
      {}
    end

    # 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射，同一用户并发改可忽略）
    def set_pagination(user_id, key, size)
      now = Time.now.utc
      row = SysUiPref.where(user_id: user_id).first
      if row.nil?
        SysUiPref.new(user_id: user_id, pagination: { key => size }.to_json, create_time: now, update_time: now).save!
        return
      end
      map = begin
        JSON.parse(row.pagination || '{}')
      rescue JSON::ParserError => e
        warn e.full_message
        {}
      end
      map[key] = size
      SysUiPref.where(id: row.id).update_all(pagination: map.to_json, update_time: now)
    end
  end
end
