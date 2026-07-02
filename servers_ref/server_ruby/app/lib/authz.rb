require 'json'

# 权限/角色守卫 + 数据权限 SQL 拼接
# 逐字对齐 NestJS RolePermissionAuthGuard(guards.ts) + DataScopeInterceptor(interceptors.ts)
# - 从 Redis 读 permissions/role_keys/roles 缓存
# - god-mode：roleKeys 含 admin 或 permissions 含 *:*:* 任一即放行
# - OR(some)/AND(every) 匹配；缓存全 null → 会话过期(401)
module Authz
  module_function

  def redis = RedisConn.conn

  # 校验当前用户是否满足权限串要求。logical: :or(默认)/:and
  # 满足放行；否则抛 ApiException（会话过期 401 / 权限不足 500）
  def require_permissions(user_id, permission_arr, logical: :or, lang: I18nCatalog::DEFAULT_LANG)
    return if permission_arr.nil? || permission_arr.empty?

    # 纯权限校验 1 次 GET（热路径），但需兼顾 god-mode 的 *:*:*，故同时取 role_keys
    pipe = redis.pipelined do |p|
      p.get(RedisKeys.admin_role_keys(user_id))
      p.get(RedisKeys.admin_permissions(user_id))
    end
    role_set = parse_set(pipe[0])
    permission_set = parse_set(pipe[1])
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: lang), 401) if role_set.nil? && permission_set.nil?
    return if super?(role_set, permission_set)
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: lang), 401) if permission_set.nil?

    check = match(permission_arr, permission_set, logical)
    raise ApiException.new(I18nCatalog.t('common.forbidden', lang: lang)) unless check
  end

  # 校验当前用户是否满足角色键要求
  def require_roles(user_id, role_arr, logical: :or, lang: I18nCatalog::DEFAULT_LANG)
    return if role_arr.nil? || role_arr.empty?

    pipe = redis.pipelined do |p|
      p.get(RedisKeys.admin_role_keys(user_id))
      p.get(RedisKeys.admin_permissions(user_id))
    end
    role_set = parse_set(pipe[0])
    permission_set = parse_set(pipe[1])
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: lang), 401) if role_set.nil? && permission_set.nil?
    return if super?(role_set, permission_set)
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: lang), 401) if role_set.nil?

    check = match(role_arr, role_set, logical)
    raise ApiException.new(I18nCatalog.t('common.forbidden', lang: lang)) unless check
  end

  # 拼接数据权限 WHERE 片段（对齐 DataScopeInterceptor.setDataScope）
  # 别名白名单校验防注入；roles 从 admin_roles 缓存读（含 data_scope）
  # data_scope: 1=全部(返回 nil 不过滤) 2=自定义 3=本部门 4=本部门及以下 5=仅本人；admin 不过滤
  # fail-closed: 非 admin 且无任何规则 → 仅本人
  def data_scope_sql(user_id, dept_alias: 'dept', user_alias: 'user', lang: I18nCatalog::DEFAULT_LANG)
    alias_pattern = /\A[a-z][a-z0-9_]*\z/i
    unless dept_alias =~ alias_pattern && user_alias =~ alias_pattern
      raise ApiException.new('非法参数', 400)
    end

    roles_raw = redis.get(RedisKeys.admin_roles(user_id))
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: lang), 401) if roles_raw.nil?

    roles = JSON.parse(roles_raw)
    return nil if roles.any? { |r| r['roleKey'] == 'admin' }

    dept_id_raw = redis.get(RedisKeys.admin_dept_id(user_id))
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: lang), 401) if dept_id_raw.nil?

    has_dept = !dept_id_raw.to_s.empty?
    dept_id = dept_id_raw.to_i
    uid = user_id.to_i
    conditions = []
    roles.each do |role|
      case role['dataScope']
      when '1' # 全部
        return nil
      when '2' # 自定义
        conditions << "#{dept_alias}.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = #{role['roleId'].to_i} )"
      when '3' # 本部门（无部门降级为仅本人）
        conditions << (has_dept ? "#{dept_alias}.dept_id = #{dept_id}" : "#{user_alias}.user_id = #{uid}")
      when '4' # 本部门及以下
        conditions << if has_dept
                        "#{dept_alias}.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.#{dept_id}.%')"
                      else
                        "#{user_alias}.user_id = #{uid}"
                      end
      when '5' # 仅本人
        conditions << "#{user_alias}.user_id = #{uid}"
      end
    end

    # fail-closed
    conditions << "#{user_alias}.user_id = #{uid}" if conditions.empty?
    "(#{conditions.join(' OR ')})"
  end

  def parse_set(raw)
    return nil if raw.nil?

    JSON.parse(raw).to_set
  end

  def super?(role_set, permission_set)
    (role_set && role_set.include?('admin')) || (permission_set && permission_set.include?('*:*:*'))
  end

  def match(required, owned, logical)
    logical == :and ? required.all? { |x| owned.include?(x) } : required.any? { |x| owned.include?(x) }
  end
end
