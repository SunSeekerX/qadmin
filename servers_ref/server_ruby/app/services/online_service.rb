require 'json'

# 在线用户服务：SCAN qadmin:admin:online:* 聚合 + 强退（删 token + online key）
# 逐行对齐 NestJS OnlineService(mon_online.service.ts)。禁 KEYS，用 SCAN
class OnlineService
  class << self
    def redis = RedisConn.conn

    # 在线列表：SCAN online key → pipeline GET → JSON 解析（系统边界防损坏）→ 按 ip/name 过滤
    def online(ipaddr: '', user_name: '')
      ipaddr = ipaddr.to_s
      user_name = user_name.to_s
      all = []
      cursor = '0'
      loop do
        cursor, keys = redis.scan(cursor, match: RedisKeys::ADMIN_ONLINE_ALL_PATTERN, count: 100)
        unless keys.empty?
          # 同批 pipeline 里 GET 记录 + TTL 取会话剩余有效期，结果按 [get, ttl] 成对排列
          vals = redis.pipelined do |p|
            keys.each do |k|
              p.get(k)
              p.ttl(k)
            end
          end
          keys.each_index do |i|
            val = vals[i * 2]
            next if val.nil? || val.empty?

            begin
              data = JSON.parse(val)
              all << present(data, vals[i * 2 + 1]) if data['userName'] && !data['userName'].to_s.empty?
            rescue JSON::ParserError => e
              warn e.full_message
            end
          end
        end
        break if cursor == '0'
      end
      rows = all.select { |item| item['ipaddr'].to_s.include?(ipaddr) && item['userName'].to_s.include?(user_name) }
      [rows, rows.length]
    end

    # 单条强退：只踢指定 session，不影响同用户其他会话（对齐 NestJS deletOnline）
    def force_logout(token_key)
      raw = redis.get(token_key)
      return if raw.nil?

      begin
        data = JSON.parse(raw)
        jwt = data['jwtToken']
        if jwt && !jwt.to_s.empty?
          # 从 tokenKey 反解 userId：qadmin:admin:online:{userId}:{sessionId}
          user_id = token_key.sub("#{RedisKeys::ADMIN_ONLINE_PREFIX}:", '').split(':').first
          # 单会话 token key（仅匹配时删）
          redis.del(RedisKeys.admin_token(user_id)) if redis.get(RedisKeys.admin_token(user_id)) == jwt
          # 多会话 Set 移除该条 token
          redis.srem(RedisKeys.admin_tokens(user_id), jwt)
        end
      rescue JSON::ParserError => e
        warn e.full_message
      end

      # 只删这条 online key
      redis.del(token_key)
    end

    private

    # 在线行（对齐 ResMonOnlineDto 字段）
    # ttl 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
    def present(data, ttl)
      expire_sec = ttl.to_i == -2 ? 0 : ttl.to_i
      {
        'tokenId' => data['tokenId'], 'userName' => data['userName'], 'browser' => data['browser'],
        'deptName' => data['deptName'], 'ipaddr' => data['ipaddr'], 'loginTime' => data['loginTime'],
        'os' => data['os'], 'expireSec' => expire_sec,
        # 格式对齐同记录的 loginTime（UTC 裸串，前端按 UTC 解析后转业务时区）
        'expireTime' => expire_sec >= 0 ? (Time.now.utc + expire_sec).strftime('%Y-%m-%dT%H:%M:%S') : ''
      }
    end
  end
end
