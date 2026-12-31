require 'json'
require 'securerandom'

# 登录服务：发令牌 / getInfo / 构路由 / 登出 / 验证码。逐行对齐 NestJS LoginService / PHP LoginService
class LoginService
  # 版本号原子初始化（首登）：SET NX + GET，首次写 1，已存在读回不覆盖
  VERSION_LUA = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])".freeze

  ISSUE_SESSION = <<~LUA.freeze
    if redis.call('GET', KEYS[3]) ~= ARGV[3] then return 0 end
    redis.call('SET', KEYS[1], ARGV[1], 'EX', ARGV[4])
    redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[4])
    return 1
  LUA
  CACHE_FIELDS = <<~LUA.freeze
    for i = 1, #KEYS do
      local ttl = math.max(redis.call('TTL', KEYS[i]), tonumber(ARGV[#KEYS + 1]))
      redis.call('SET', KEYS[i], ARGV[i], 'EX', ttl)
    end
    return 1
  LUA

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

      issue_token(user, tenant_id, ip: ip, lang: lang)
    end

    # 密码及社交登录共用，同一设备的凭据与在线记录同步到期。
    def issue_token(user, tenant_id, ip:, lang:)
      user_id = user['user_id'].to_i
      sid = SecureRandom.hex(8)[0, 12]
      version_key = RedisKeys.admin_version(user_id)
      version = redis.eval(VERSION_LUA, keys: [version_key], argv: ['1']).to_i
      info = get_info(user_id, lang: lang)[:user]
      multi = user['allow_multi_session'].to_i == 1 || Env.demo?
      SessionCache.clear_sessions(user_id) unless multi
      key = multi ? RedisKeys.admin_session_token(user_id, sid) : RedisKeys.admin_token(user_id)
      online_key = RedisKeys.admin_online_session(user_id, sid)
      jwt = JwtUtil.generate(user_id: user_id, pv: version, sid: sid, tenant_id: tenant_id)
      online = JSON.generate(tokenId: online_key, sessionId: sid, jwtToken: jwt, ipaddr: ip,
                             userName: info['userName'], deptName: info.dig('dept', 'deptName').to_s,
                             loginTime: Time.now.utc.strftime('%Y-%m-%dT%H:%M:%S'))
      issued = redis.eval(ISSUE_SESSION, keys: [key, online_key, version_key],
                          argv: [jwt, online, version, Env.admin_session_idle_period])
      raise BizError.call('USER_INFO_CHANGED', lang: lang) unless issued == 1

      { token: jwt }
    end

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

      values = [user['userName'].to_s, user['nickName'].to_s, dept_id.to_s, dept_name.to_s,
                JSON.generate(permissions), JSON.generate(role_keys), JSON.generate(user['roles'])]
      redis.eval(CACHE_FIELDS, keys: RedisKeys.admin_cache_keys(user_id), argv: values << Env.admin_session_idle_period)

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

      SessionCache.revoke(payload['userId'].to_i, payload['sid'], token)
    end
  end
end
