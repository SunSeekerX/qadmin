require 'json'

# 缓存监控服务：白名单分类 + SCAN（禁 KEYS）+ 按类型取值 + 清理
# 逐行对齐 NestJS CacheService(mon_cache.service.ts)。白名单逐字排除运行态协同 key（workers/lock/repeat）
class CacheService
  class << self
    def redis = RedisConn.conn

    def get_names = MonCacheConstant::CACHE_LIST

    # 安全边界：cacheName 必须是白名单类别，cacheKey 必须落在某白名单前缀下，否则拒绝
    # 防止绕过 UI 直接读/删 qadmin:workers、分布式锁等运行态 key（破坏多后端协同）
    def assert_cache_name(cache_name)
      raise BizError.call('FORBIDDEN') unless MonCacheConstant::CACHE_LIST.any? { |i| i['cacheName'] == cache_name }
    end

    def assert_cache_key(cache_key)
      raise BizError.call('FORBIDDEN') unless MonCacheConstant::CACHE_LIST.any? { |i| cache_key.start_with?("#{i['cacheName']}:") }
    end

    def assert_cache_key_belongs_to_name(cache_name, cache_key)
      raise BizError.call('FORBIDDEN') unless cache_key.start_with?("#{cache_name}:")
    end

    # 指定缓存名下的键名列表（SCAN match `${cacheName}:*`，禁 KEYS）
    def get_keys(cache_name)
      assert_cache_name(cache_name)
      keys = []
      cursor = '0'
      loop do
        cursor, batch = redis.scan(cursor, match: "#{cache_name}:*", count: 100)
        keys.concat(batch)
        break if cursor == '0'
      end
      keys
    end

    # 按 key 类型读值：hash→JSON(hgetall)、set→smembers、string→get
    def get_value(cache_name, cache_key)
      assert_cache_name(cache_name)
      assert_cache_key(cache_key)
      assert_cache_key_belongs_to_name(cache_name, cache_key)
      cache_value =
        case redis.type(cache_key)
        when 'hash' then redis.hgetall(cache_key).to_json
        when 'set' then redis.smembers(cache_key)
        when 'string' then redis.get(cache_key)
        end
      { 'cacheValue' => cache_value, 'cacheName' => cache_name, 'cacheKey' => cache_key }
    end

    # 边扫边删，避免一次性收集海量 key 后单条 del 阻塞 Redis
    def clear_cache_name(cache_name)
      assert_cache_name(cache_name)
      cursor = '0'
      loop do
        cursor, batch = redis.scan(cursor, match: "#{cache_name}:*", count: 100)
        redis.del(*batch) unless batch.empty?
        break if cursor == '0'
      end
    end

    def clear_cache_key(cache_key)
      assert_cache_key(cache_key)
      redis.del(cache_key)
    end

    # 清理全部缓存：只清白名单（admin/captcha/sys），排除 workers/lock 运行态
    def clear_cache_all
      MonCacheConstant::CACHE_LIST.each { |i| clear_cache_name(i['cacheName']) }
    end

    # redis 信息（缓存监控仪表盘）：自解析 INFO 文本
    def get_redis_info
      parsed = parse_info(redis.info)
      {
        'dbSize' => redis.dbsize,
        'commandStats' => [
          { 'name' => '缓存命中成功', 'value' => parsed['keyspace_hits'] },
          { 'name' => '缓存命中失败', 'value' => parsed['keyspace_misses'] },
        ],
        'info' => parsed,
      }
    end

    private

    # redis INFO 文本 → 对象（跳过 # 注释与空行，按首个冒号分隔）
    def parse_info(info)
      result = {}
      # redis-rb 的 INFO 返回已是 Hash；裸文本则手动解析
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
