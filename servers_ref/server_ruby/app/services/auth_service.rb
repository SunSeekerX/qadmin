require 'bcrypt'

# 鉴权服务：token 校验 + 真实租户回绑 + 登录失败计数 + 验证码校验 + 密码校验
# 逐行对齐 NestJS sys_auth.service.ts / PHP AuthService.php
class AuthService
  SLIDE_SESSION = <<~LUA.freeze
    if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
    local ttl = redis.call('TTL', KEYS[1])
    local target = tonumber(ARGV[3])
    if ttl <= 0 or ttl >= target then return ttl end
    redis.call('EXPIRE', KEYS[1], target)
    redis.call('EXPIRE', KEYS[3], target)
    for i = 4, #KEYS do
      local current = redis.call('TTL', KEYS[i])
      if current >= 0 and current < target then redis.call('EXPIRE', KEYS[i], target) end
    end
    return target
  LUA

  class << self
    def redis = RedisConn.conn

    def validate_token(payload, token, allow_slide:, lang: I18nCatalog::DEFAULT_LANG)
      user_id = payload['userId'].to_i
      pv = payload['pv'].to_i
      sid = payload['sid'].to_s
      idle = payload['idle'].to_i
      sliding = idle.positive?
      raise BizError.call('SESSION_EXPIRED', lang: lang) if sliding && sid.empty?

      key = RedisKeys.admin_token(user_id)
      version_key = RedisKeys.admin_version(user_id)
      other_key = sliding ? RedisKeys.admin_session_token(user_id, sid) : RedisKeys.admin_tokens(user_id)
      stored_pv, single, ttl, other, other_ttl = redis.pipelined do |p|
        p.get(version_key)
        p.get(key)
        p.ttl(key)
        sliding ? p.get(other_key) : p.sismember(other_key, token)
        p.ttl(other_key)
      end
      if single != token
        raise BizError.call('SESSION_EXPIRED', lang: lang) unless sliding ? other == token : other

        key, ttl = other_key, other_ttl
      end
      raise BizError.call('USER_INFO_CHANGED', lang: lang) if stored_pv.nil? || stored_pv.to_i != pv

      # 每请求 DB 复核：停用/删除的用户即便持有有效 token 也立即拒绝
      row = SysUser.where(user_id: user_id).select(:user_id, :tenant_id, :status, :del_flag).first
      raise BizError.call('USER_NOT_EXIST', lang: lang) if row.nil? || row.del_flag != '0'
      raise BizError.call('USER_DISABLED', lang: lang) if row.status != '0'

      row_tenant = row.tenant_id.to_i
      raise BizError.call('TENANT_CHANGED', lang: lang) if Env.tenant_enable? && row_tenant != payload['tenantId'].to_i

      now = Time.now.to_i
      maximum = payload['exp'].to_i
      raise BizError.call('SESSION_EXPIRED', lang: lang) if maximum <= now || ttl == -2

      target = [idle, maximum - now].min
      step = idle <= 60 ? [idle / 4, 1].max : (idle / 24).clamp(30, 3600)
      if allow_slide && ttl.positive? && ttl < target && idle - ttl >= step
        keys = [key, version_key, RedisKeys.admin_online_session(user_id, sid), *RedisKeys.admin_cache_keys(user_id)]
        ttl = redis.eval(SLIDE_SESSION, keys: keys, argv: [token, pv, target])
        raise BizError.call('SESSION_EXPIRED', lang: lang) if ttl.negative?
      end
      expires = ttl.negative? ? maximum : [now + ttl, maximum].min
      [row_tenant, { idleExpireAt: expires * 1000, maxExpireAt: maximum * 1000 }]
    end

    # 登录失败计数（按 IP，>=3 次需验证码）
    def login_attempts(ip) = (redis.get(RedisKeys.admin_login_attempts(ip)) || '0').to_i

    def reset_login_attempts(ip) = redis.del(RedisKeys.admin_login_attempts(ip))

    def increment_login_attempts(ip)
      key = RedisKeys.admin_login_attempts(ip)
      redis.incr(key)
      redis.expire(key, RedisKeys::TTL_LOGIN_ATTEMPTS)
    end

    # 验证码校验：取出即删，大小写不敏感
    def check_img_captcha(uuid, code, lang: I18nCatalog::DEFAULT_LANG)
      stored = uuid ? redis.get(RedisKeys.captcha_img(uuid)) : nil
      if stored.nil? || stored.empty? || code.to_s.downcase != stored.downcase
        raise BizError.call('CAPTCHA_ERROR', lang: lang)
      end

      redis.del(RedisKeys.captcha_img(uuid))
    end

    # 账号密码校验：bcrypt compare（round10，与 NestJS bcryptjs 互验）
    def validate_user(username, password, lang: I18nCatalog::DEFAULT_LANG)
      user = UserService.find_one_by_username(username)
      raise BizError.call('USER_PASSWORD_ERROR', lang: lang) if user.nil?
      raise BizError.call('USER_PASSWORD_ERROR', lang: lang) unless bcrypt_check(password, user['password'])

      user
    end

    # bcrypt 校验：标准 $2a/$2b 兼容。ruby bcrypt 接受 $2a/$2b/$2y
    def bcrypt_check(plain, hash)
      return false if hash.nil? || hash.empty?

      BCrypt::Password.new(hash) == plain
    rescue BCrypt::Errors::InvalidHash => e
      warn e.full_message
      false
    end

    def bcrypt_hash(plain) = BCrypt::Password.create(plain, cost: 10).to_s
  end
end
