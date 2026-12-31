require 'json'

# 薄壳基类：信封渲染 + JWT 守卫 + 统一异常处理
# 信封对齐 NestJS AjaxResult / PHP Result：成功 {code:200,msg,...}，失败 {code,msg,errCode?}
# HTTP 状态：401/500 -> HTTP 200，403/400 -> HTTP=code
class ApplicationController < ActionController::API
  # rescue_from 按声明逆序匹配（后声明者优先）。ApiException < StandardError，
  # 必须让 ApiException 后声明才能命中其专用 handler，否则被 StandardError 兜底吞成 code 500
  rescue_from StandardError, with: :handle_standard_error
  rescue_from ApiException, with: :handle_api_exception

  # 请求结束清理租户上下文（线程复用下防串租户）
  around_action :clear_tenant_context
  # API 访问日志采集（最外层包裹，捕获 action 异常以记 5xx 后原样重抛交 rescue_from 渲染）
  around_action :capture_api_log

  def clear_tenant_context
    yield
  ensure
    Thread.current[TenantContext::KEY] = nil
  end

  # 未匹配路由/错误方法兜底：{code:404, msg:"Cannot <METHOD> <path>"} + HTTP 404（对齐 NestJS 默认 404）
  def route_not_found
    render json: { code: 404, msg: "Cannot #{request.request_method} #{request.path}" }, status: 404
  end

  # 采集访问日志：正常返回从响应 envelope 读 code/msg；异常按异常推导后重抛
  # 对齐 NestJS ApiAccessLogInterceptor tap({next,error}) + PHP AccessLogMiddleware
  def capture_api_log
    unless ApiLogCapture.enabled?
      yield
      return
    end
    start = Process.clock_gettime(Process::CLOCK_MONOTONIC)
    begin
      yield
    rescue ApiException => e
      record_api_log(start, e.err_code, e) # ApiException 已知 http_status，按其推导
      raise
    rescue StandardError => e
      record_api_log(start, 500, e)
      raise
    else
      record_api_log(start, nil, nil)
    end
  end

  # 从响应或异常推导 status/resultCode/resultMsg 后交 ApiLogCapture 落库
  def record_api_log(start, err_status, err)
    ms = ((Process.clock_gettime(Process::CLOCK_MONOTONIC) - start) * 1000).round
    if err
      http_status = err.is_a?(ApiException) ? err.http_status : 200
      result_code = err_status
      result_msg = err.message.to_s
    else
      body = parse_envelope(response.body)
      http_status = response.status
      result_code = body[:code]
      result_msg = body[:msg]
    end
    ApiLogCapture.record(
      request: request, user_id: @current_user_id || 0, duration_ms: ms,
      status: http_status, result_code: result_code, result_msg: result_msg, err: err
    )
  rescue StandardError => e
    warn e.full_message
  end

  # 从响应体读 envelope 的 code/msg；非 JSON（如二进制下载）兜底 code=200 msg=Ok
  def parse_envelope(body)
    data = JSON.parse(body.to_s)
    return { code: 200, msg: 'Ok' } unless data.is_a?(Hash)

    { code: data['code'].is_a?(Numeric) ? data['code'].to_i : 200, msg: data['msg'].to_s }
  rescue JSON::ParserError
    { code: 200, msg: 'Ok' }
  end

  # 请求语言（按 Accept-Language 协商）
  def req_lang = @req_lang ||= I18nCatalog.resolve_lang(request.headers['Accept-Language'])

  # 客户端 IP（取真实来源）
  def client_ip
    request.headers['X-Forwarded-For']&.split(',')&.first&.strip || request.remote_ip
  end

  # 上传请求体大小边界守卫：按 Content-Length 在读 body 前早拒，对齐 NestJS FileInterceptor(limits.fileSize)/Swift body:.collect(maxSize)
  # multipart 整体略大于文件本体（含 boundary/字段头），放宽 1MB 余量再拒，避免误杀刚好接近上限的合法上传
  # 注：这是边界早拒（不读进内存），落盘前各处仍用 uploaded.size 二次校验单文件本体
  def guard_upload_size!(max_bytes = FileController::UPLOAD_MAX_FILE_SIZE)
    len = request.content_length.to_i
    raise ApiException.new('上传文件超过大小限制（20MB）') if len > max_bytes + 1024 * 1024
  end

  # ========== 信封渲染 ==========

  # 成功，只有 code/msg
  def render_ok(msg = 'Ok')
    render json: { code: 200, msg: msg }
  end

  # 成功，data 嵌套 {code,msg,data}
  def render_data(data, msg = 'Ok')
    render json: { code: 200, msg: msg, data: data }
  end

  # 分页 {code,msg,data:{rows,total}} — 经 NestJS ReponseTransformInterceptor 等价包装，前端统一读 res.data.rows
  def render_page(rows, total, msg = 'Ok')
    render json: { code: 200, msg: msg, data: { rows: rows, total: total } }
  end

  # ========== JWT 守卫 ==========

  # 鉴权：验签+过期 -> Redis 取 token 比对 -> pv 比对 -> DB 用户状态 -> 注入 @current_user_id/@tenant_id
  # 对齐 NestJS JwtStrategy.validate + validateToken
  def authenticate!
    auth = request.headers['Authorization']
    raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: req_lang), 401) if auth.nil? || !auth.start_with?('Bearer ')

    token = auth[7..]
    begin
      payload = JwtUtil.parse(token)
    rescue JWT::DecodeError => e
      warn e.full_message
      raise ApiException.new(I18nCatalog.t('common.unauthorized', lang: req_lang), 401)
    end

    # 普通请求首次鉴权可续期，SSE 复用同一控制器时逐帧验权、按空闲窗口保活。
    now = Process.clock_gettime(Process::CLOCK_MONOTONIC)
    due = !@next_session_touch || now >= @next_session_touch
    real_tenant, @session_times = AuthService.validate_token(payload, token, allow_slide: due, lang: req_lang)
    @next_session_touch = now + (payload['idle'].to_i / 3).clamp(15, 900) if due
    @current_user_id = payload['userId'].to_i
    @tenant_id = real_tenant
    # 租户安全校验（对齐 NestJS TenantSecurityGuard）：多租户开启时按请求头 tenant-id 校验
    # - 平台超管(jwt=0)：可跨租户，但 header 指定的目标租户须合法（存在/未停用/未过期），否则 403
    # - 普通租户：header 与 jwt 不一致即越权 403
    enforce_tenant_security!(real_tenant)
    # 鉴权后建立租户上下文（线程局部），随请求结束在 around_action 清理
    Thread.current[TenantContext::KEY] = { tenant_id: real_tenant, ignore: false }
  end

  # 租户安全：读 header tenant-id，按平台超管/普通租户分别校验（对齐 NestJS TenantSecurityGuard）
  def enforce_tenant_security!(jwt_tenant)
    return unless TenantContext.enabled?

    raw = request.headers['tenant-id']
    header_tenant = raw.nil? || raw.to_s.strip.empty? ? nil : raw.to_i
    if jwt_tenant == 0
      TenantService.valid_tenant(header_tenant, lang: req_lang) if header_tenant && header_tenant != 0
    elsif header_tenant && header_tenant != jwt_tenant
      raise ApiException.new('无权访问该租户的数据', 403)
    end
  end

  attr_reader :current_user_id, :tenant_id

  # ========== 权限/数据权限 ==========

  # 权限串校验（对齐 @RequiresPermissions）。在 before_action 或 action 内调用
  def require_permissions!(permissions, logical: :or)
    Authz.require_permissions(current_user_id, Array(permissions), logical: logical, lang: req_lang)
  end

  # 角色校验（对齐 @RequiresRoles）
  def require_roles!(roles, logical: :or)
    Authz.require_roles(current_user_id, Array(roles), logical: logical, lang: req_lang)
  end

  # 平台超管校验（对齐 PlatformAdminGuard）：仅系统租户(tenantId=0)可操作租户/套餐管理
  def require_platform_admin!
    raise ApiException.new('仅平台超级管理员可操作', 403) if tenant_id != 0
  end

  # 数据权限 SQL 片段（对齐 @DataScope + DataScopeSql），无过滤返回 nil
  def data_scope_sql(dept_alias: 'dept', user_alias: 'user')
    Authz.data_scope_sql(current_user_id, dept_alias: dept_alias, user_alias: user_alias, lang: req_lang)
  end

  # 分页入参（pageNum 1基 / pageSize），返回 [offset, limit]；pageSize 缺省 0=不限
  def pagination
    page_num = params[:pageNum].to_i
    page_size = params[:pageSize].to_i
    offset = page_num.positive? && page_size.positive? ? (page_num - 1) * page_size : 0
    [offset, page_size]
  end

  # 请求参数校验（对齐 NestJS DTO class-validator + 全局 ValidationPipe），失败抛 VALIDATION_FAILED
  def validate!(&block)
    Validator.check(params, lang: req_lang, &block)
  end

  # 当前操作人用户名（缓存优先，回退 DB）；写入 create_by/update_by 用
  def current_user_name
    @current_user_name ||= RedisConn.conn.get(RedisKeys.admin_name(current_user_id)) ||
                           UserService.find_by_id_scoped(current_user_id)&.user_name.to_s
  end

  private

  def handle_api_exception(e)
    body = { code: e.err_code, msg: e.message }
    body[:errCode] = e.biz_code if e.biz_code
    render json: body, status: e.http_status
  end

  def handle_standard_error(e)
    # 所有未捕获错误打印完整堆栈，禁止静默吞
    warn e.full_message
    msg = Env.dev? ? e.message : '服务器内部错误'
    render json: { code: 500, msg: msg }, status: 200
  end
end
