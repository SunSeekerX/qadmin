# i18n 语言目录 + 错误码注册表 —— 跨后端逐字一致契约
# 对齐 NestJS common/i18n/{error_code,locales}.ts、PHP BizErrors/Locales
# catalog key 名各后端逐字对齐 NestJS locales.ts
module I18nCatalog
  module_function

  DEFAULT_LANG = 'zh-CN'.freeze

  CATALOGS = {
    'zh-CN' => {
      'common.success' => '操作成功',
      'common.fail' => '操作失败',
      'common.unauthorized' => '登录状态已过期',
      'common.forbidden' => '暂无权限访问，请联系管理员',
      'common.not_found' => '请求的资源不存在',
      'user.not_exist' => '用户不存在',
      'user.password_error' => '用户名或密码错误',
      'user.disabled' => '账号已被停用',
      'captcha.error' => '验证码错误',
      'tenant.not_exist' => '租户不存在',
      'tenant.disabled' => '租户【{name}】已被停用',
      'tenant.expired' => '租户【{name}】已过期',
      'tenant.missing' => '租户标识缺失，请选择租户后登录',
      'tenant.changed' => '租户信息已变更，请重新登录',
      'user.info_changed' => '用户信息已被修改',
      'user.not_exist_or_deleted' => '用户不存在或已被删除',
      'common.validation_failed' => '请求参数校验失败',
    }.freeze,
    'en-US' => {
      'common.success' => 'Success',
      'common.fail' => 'Operation failed',
      'common.unauthorized' => 'Login expired',
      'common.forbidden' => 'No permission, please contact admin',
      'common.not_found' => 'Resource not found',
      'user.not_exist' => 'User not found',
      'user.password_error' => 'Wrong username or password',
      'user.disabled' => 'Account disabled',
      'captcha.error' => 'Captcha error',
      'tenant.not_exist' => 'Tenant not found',
      'tenant.disabled' => 'Tenant [{name}] disabled',
      'tenant.expired' => 'Tenant [{name}] expired',
      'tenant.missing' => 'Tenant identifier missing, please select a tenant to log in',
      'tenant.changed' => 'Tenant changed, please log in again',
      'user.info_changed' => 'User info has been changed',
      'user.not_exist_or_deleted' => 'User not found or deleted',
      'common.validation_failed' => 'Validation failed',
    }.freeze,
  }.freeze

  # 错误码注册表：语义码 => [catalog key, status]
  # status：500=默认(HTTP200/body code500)；401=会话失效(body code401)；其余按 HTTP 语义
  BIZ_ERRORS = {
    'CAPTCHA_ERROR' => ['captcha.error', 500],
    'USER_PASSWORD_ERROR' => ['user.password_error', 500],
    'TENANT_MISSING' => ['tenant.missing', 500],
    'SESSION_EXPIRED' => ['common.unauthorized', 401],
    'USER_INFO_CHANGED' => ['user.info_changed', 401],
    'USER_NOT_EXIST' => ['user.not_exist_or_deleted', 401],
    'USER_DISABLED' => ['user.disabled', 401],
    'TENANT_CHANGED' => ['tenant.changed', 401],
    'FORBIDDEN' => ['common.forbidden', 403],
    'NOT_FOUND' => ['common.not_found', 500],
    'VALIDATION_FAILED' => ['common.validation_failed', 400],
    'TENANT_NOT_EXIST' => ['tenant.not_exist', 403],
    'TENANT_DISABLED' => ['tenant.disabled', 403],
    'TENANT_EXPIRED' => ['tenant.expired', 403],
  }.freeze

  # 协商语言：I18N_FORCE_LANG > (enabled ? accept-language : default)
  def resolve_lang(accept_language)
    return Env.i18n_force_lang if Env.i18n_force_lang && !Env.i18n_force_lang.empty?
    return Env.i18n_default_lang unless Env.i18n_enabled?

    first = (accept_language || '').split(',').first&.split(';')&.first&.strip
    return Env.i18n_default_lang if first.nil? || first.empty?

    CATALOGS.key?(first) ? first : Env.i18n_default_lang
  end

  # 渲染：按语言取 catalog，缺失回退默认语言，再回退 key 原文；{name} 占位替换
  def t(key, lang: DEFAULT_LANG, args: nil)
    catalog = CATALOGS[lang] || CATALOGS[Env.i18n_default_lang] || CATALOGS[DEFAULT_LANG]
    msg = catalog[key] || CATALOGS[DEFAULT_LANG][key] || key
    return msg unless args

    args.each { |k, v| msg = msg.gsub("{#{k}}", v.to_s) }
    msg
  end
end
