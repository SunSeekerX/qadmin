require 'json'
require 'securerandom'

# 登录服务：发令牌 / getInfo / 构路由 / 登出 / 验证码。逐行对齐 NestJS LoginService / PHP LoginService
class LoginService
  # 版本号原子初始化（首登）：SET NX + GET，首次写 1，已存在读回不覆盖
  VERSION_LUA = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])".freeze

  class << self
    def redis = RedisConn.conn

    # 创建图片验证码（仅当该 IP 失败达阈值才需要；force=true 强制下发）
    def create_image_captcha(ip, force: false)
      enabled = force || AuthService.login_attempts(ip) >= 3
      return { captchaEnabled: false } unless enabled

      svg, answer = Captcha.math
      uuid = SecureRandom.hex(16)
      redis.set(RedisKeys.captcha_img(uuid), answer, ex: RedisKeys::TTL_CAPTCHA)
      { captchaEnabled: true, img: svg, uuid: uuid }
    end

    # 账号密码登录：租户闸门 + 验证码闸门 + 校验 + 失败计数，成功发令牌
    # 对齐 NestJS LocalStrategy + login.service.issueToken
    def login(username:, password:, uuid:, code:, ip:, user_agent:, client_tenant_id:, lang: I18nCatalog::DEFAULT_LANG)
      tenant_id = 0
      if Env.tenant_enable?
        raise BizError.call('TENANT_MISSING', lang: lang) if client_tenant_id.nil?

        TenantService.valid_tenant(client_tenant_id, lang: lang)
        tenant_id = client_tenant_id
      end

      AuthService.check_img_captcha(uuid, code, lang: lang) if AuthService.login_attempts(ip) >= 3

      begin
        user = AuthService.validate_user(username, password, lang: lang)
      rescue ApiException => e
        AuthService.increment_login_attempts(ip)
        raise e
      end
      AuthService.reset_login_attempts(ip)

      issue_token(user, tenant_id)
    end

    # 发放登录令牌（与社交登录共用）
    def issue_token(user, tenant_id)
      user_id = user['user_id'].to_i
      session_id = SecureRandom.hex(8)[0, 12]

      # 原子化版本号：SET NX + GET，首次写 1，后续读回不覆盖
      version = redis.eval(VERSION_LUA, keys: [RedisKeys.admin_version(user_id)], argv: ['1']).to_i

      jwt = JwtUtil.generate(user_id: user_id, pv: version, sid: session_id, tenant_id: tenant_id)
      ttl = RedisKeys::TTL_ADMIN_TOKEN

      user_info = UserService.find_by_id(user_id)
      multi = (user_info && user_info['allow_multi_session'].to_i == 1) || Env.demo?
      if multi
        redis.del(RedisKeys.admin_online(user_id))
        redis.del(RedisKeys.admin_token(user_id))
        redis.sadd(RedisKeys.admin_tokens(user_id), jwt)
        redis.expire(RedisKeys.admin_tokens(user_id), ttl)
      else
        clear_user_online_sessions(user_id)
        redis.set(RedisKeys.admin_token(user_id), jwt, ex: ttl)
      end

      # token 存储完成后再加载权限缓存
      get_info(user_id)
      { token: jwt }
    end

    # 取用户信息 + 写权限缓存（pipeline 回填，TTL 对齐 token）
    def get_info(user_id, lang: I18nCatalog::DEFAULT_LANG)
      user = UserService.find_one_user_all_by_id(user_id)
      raise BizError.call('USER_INFO_CHANGED', lang: lang) if user.nil?

      dept_id = user.dig('dept', 'deptId') || ''
      dept_name = user.dig('dept', 'deptName') || ''
      role_keys = user['roles'].map { |r| r['roleKey'] }
      permissions =
        if role_keys.empty?
          []
        elsif role_keys.include?('admin')
          ['*:*:*']
        else
          MenuService.get_all_permissions_by_roles(user['roles'].map { |r| r['roleId'] })
        end

      ttl = RedisKeys::TTL_ADMIN_TOKEN
      redis.pipelined do |p|
        p.set(RedisKeys.admin_name(user_id), user['userName'].to_s, ex: ttl)
        p.set(RedisKeys.admin_nick_name(user_id), user['nickName'].to_s, ex: ttl)
        p.set(RedisKeys.admin_dept_id(user_id), dept_id.to_s, ex: ttl)
        p.set(RedisKeys.admin_dept_name(user_id), dept_name.to_s, ex: ttl)
        p.set(RedisKeys.admin_permissions(user_id), JSON.generate(permissions), ex: ttl)
        p.set(RedisKeys.admin_role_keys(user_id), JSON.generate(role_keys), ex: ttl)
        p.set(RedisKeys.admin_roles(user_id), JSON.generate(user['roles']), ex: ttl)
      end

      { permissions: permissions, roles: role_keys, user: user }
    end

    def get_router_by_user(user_id)
      user = UserService.find_one_user_all_by_id(user_id)
      return [] if user.nil?

      role_keys = user['roles'].map { |r| r['roleKey'] }
      is_admin = role_keys.include?('admin')
      role_ids = user['roles'].map { |r| r['roleId'] }
      return [] if !is_admin && role_ids.empty?

      MenuService.get_menu_list(is_admin, role_ids)
    end

    # 退出登录：移除 token（单/多会话）+ 清当前会话在线 key
    def logout(token)
      payload = JwtUtil.parse_ignore_expiry(token)
      return if payload.nil?

      user_id = payload['userId'].to_i
      sid = payload['sid']
      removed = redis.srem(RedisKeys.admin_tokens(user_id), token)
      if removed.to_i.zero?
        redis.del(RedisKeys.admin_token(user_id)) if redis.get(RedisKeys.admin_token(user_id)) == token
      end
      redis.del(RedisKeys.admin_online_session(user_id, sid)) if sid
      redis.del(RedisKeys.admin_online(user_id))
    end

    private

    def clear_user_online_sessions(user_id)
      redis.del(RedisKeys.admin_online(user_id))
      cursor = '0'
      loop do
        cursor, keys = redis.scan(cursor, match: RedisKeys.admin_online_pattern(user_id), count: 50)
        redis.del(*keys) unless keys.empty?
        break if cursor == '0'
      end
    end
  end
end
