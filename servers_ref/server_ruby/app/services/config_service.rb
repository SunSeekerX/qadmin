require 'json'

# 参数设置服务（CRUD + 缓存读穿透 + 写广播）
# 逐字对齐 NestJS SysConfigService。无前缀表 sys_config，无 ORM 关系，无租户隔离
# 缓存物理 key qadmin:sys:config:{configKey}，与 NestJS 共享运行态
class ConfigService
  class << self
    def redis = RedisConn.conn

    # 新增或更改（键名重复抛错；update 传 configId 排除自身），改键时旧 key 缓存一并失效
    def add_or_update(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      config_id = attrs['configId']
      is_update = config_id && config_id.to_i.positive?
      existing = is_update ? find_by_id(config_id) : nil
      dup = find_by_config_key(attrs['configKey'], is_update ? config_id : nil)
      raise ApiException.new('参数键值已存在，请更换') if dup

      now = Time.now.utc
      row = build_row(attrs)
      if is_update
        row[:update_by] = user_name
        row[:update_time] = now
        SysConfig.where(config_id: config_id).update_all(row)
        redis.del(RedisKeys.sys_config(existing.config_key)) if existing && existing.config_key != attrs['configKey']
      else
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
        SysConfig.new(row).save!
      end
      redis.del(RedisKeys.sys_config(attrs['configKey']))
      broadcast_config_change
    end

    # 分页查询：configName/configKey 模糊、configType 精确、params 时间范围（右闭含 end）
    def list(config_name: nil, config_key: nil, config_type: nil, begin_time: nil, end_time: nil, offset: 0, limit: 0)
      q = SysConfig.all
      q = q.where('config_name LIKE ?', "%#{config_name}%") if config_name && !config_name.empty?
      q = q.where('config_key LIKE ?', "%#{config_key}%") if config_key && !config_key.empty?
      q = q.where(config_type: config_type) if config_type && !config_type.empty?
      q = q.where('create_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('create_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |c| config_row(c) }
      [rows, total]
    end

    def find_by_id(config_id)
      SysConfig.where(config_id: config_id).first
    end

    # 通过 id 数组删除：DELETE WHERE config_id IN (...)，删前取 configKey 失效缓存
    def delete(config_id_arr)
      ids = config_id_arr.map(&:to_i)
      return if ids.empty?

      keys = SysConfig.where(config_id: ids).pluck(:config_key).map { |k| RedisKeys.sys_config(k) }
      SysConfig.where(config_id: ids).delete_all
      redis.del(*keys) unless keys.empty?
      broadcast_config_change
    end

    # 按 configKey 查重，config_id 存在则排除自身
    def find_by_config_key(config_key, config_id = nil)
      q = SysConfig.where(config_key: config_key)
      q = q.where.not(config_id: config_id) if config_id && config_id.to_i.positive?
      q.first
    end

    # 懒查询参数值并写入 Redis 缓存（read-then-rebuild，负缓存 ''，写 TTL 防永不过期残留旧值）
    # 空串视为未命中（对齐 NestJS `if (configValue)` / PHP `if ($cached)` 的 falsy 语义）
    def lazy_find_by_config_key(config_key)
      cached = redis.get(RedisKeys.sys_config(config_key))
      return cached if cached && !cached.empty?

      row = find_by_config_key(config_key)
      value = row ? row.config_value.to_s : ''
      redis.set(RedisKeys.sys_config(config_key), value, ex: RedisKeys::TTL_CONFIG_CACHE)
      value
    end

    # 清除缓存：SCAN match qadmin:sys:config:* 后 DEL（禁用 KEYS），并广播
    def refresh_cache
      cursor = '0'
      loop do
        cursor, keys = redis.scan(cursor, match: RedisKeys::SYS_CONFIG_PATTERN, count: 100)
        redis.del(*keys) unless keys.empty?
        break if cursor == '0'
      end
      broadcast_config_change
    end

    private

    # 配置变更广播（跨后端契约）：INCR 版本号 + PUBLISH，通知持 L1 内存缓存的他端失效
    def broadcast_config_change
      version = redis.incr(RedisKeys::CONFIG_VERSION)
      redis.publish(RedisKeys::CONFIG_REFRESH, version.to_s)
    end

    def config_row(c)
      {
        'configId' => c.config_id, 'configName' => c.config_name, 'configKey' => c.config_key,
        'configValue' => c.config_value, 'configType' => c.config_type,
        'createTime' => c.create_time, 'updateTime' => c.update_time,
        'createBy' => c.create_by, 'updateBy' => c.update_by, 'remark' => c.remark
      }
    end

    # 组装写入列（白名单）
    def build_row(attrs)
      {
        config_name: attrs['configName'], config_key: attrs['configKey'],
        config_value: attrs['configValue'], config_type: attrs['configType'] || 'N',
        remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end
  end
end
