require 'bcrypt'

# 鉴权服务：token 校验 + 真实租户回绑 + 登录失败计数 + 验证码校验 + 密码校验
# 逐行对齐 NestJS sys_auth.service.ts / PHP AuthService.php
class AuthService
  class << self
    def redis = RedisConn.conn

    # 校验 token（单/多会话 + 密码版本 + DB 用户状态 + 租户回绑），返回真实租户号
    # 对齐 NestJS validateToken
    def validate_token(user_id, pv, token, token_tenant, lang: I18nCatalog::DEFAULT_LANG)
      single = redis.get(RedisKeys.admin_token(user_id))
      if single != token
        raise BizError.call('SESSION_EXPIRED', lang: lang) unless redis.sismember(RedisKeys.admin_tokens(user_id), token)
      end

      stored_pv = redis.get(RedisKeys.admin_version(user_id))
      raise BizError.call('USER_INFO_CHANGED', lang: lang) if stored_pv.nil? || stored_pv.to_i != pv

      # 每请求 DB 复核：停用/删除的用户即便持有有效 token 也立即拒绝
      row = SysUser.where(user_id: user_id).select(:user_id, :tenant_id, :status, :del_flag).first
      raise BizError.call('USER_NOT_EXIST', lang: lang) if row.nil? || row.del_flag != '0'
      raise BizError.call('USER_DISABLED', lang: lang) if row.status != '0'

      row_tenant = row.tenant_id.to_i
      raise BizError.call('TENANT_CHANGED', lang: lang) if Env.tenant_enable? && row_tenant != token_tenant

      row_tenant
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
