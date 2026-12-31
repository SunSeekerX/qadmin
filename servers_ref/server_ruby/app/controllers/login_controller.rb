# 登录认证控制器（薄壳）。captcha/login/logout 公开，getInfo/getRouters 需鉴权
# 端点对齐 NestJS LoginController / PHP LoginController
class LoginController < ApplicationController
  # 鉴权端点先过守卫
  before_action :authenticate!, only: %i[get_info get_routers session_heartbeat]

  # GET captchaImage —— SVG 数学验证码（仅当该 IP 失败达阈值；scene=register 强制下发）
  def captcha_image
    force = params[:scene] == 'register'
    render_data(LoginService.create_image_captcha(client_ip, force: force))
  end

  # GET check-captcha-required —— 登录页据此决定是否显示验证码
  def check_captcha_required
    render_data({ captchaRequired: AuthService.login_attempts(client_ip) >= 3 })
  end

  # POST login —— 账号密码登录
  def login
    # 登录租户以 tenant-id 头为准（对齐 PHP/NestJS）
    raw_tenant = request.headers['tenant-id']
    client_tenant_id = raw_tenant.to_s =~ /\A\d+\z/ ? raw_tenant.to_i : nil
    result = LoginService.login(
      username: params[:username].to_s,
      password: params[:password].to_s,
      uuid: params[:uuid],
      code: params[:code],
      ip: client_ip,
      user_agent: request.headers['User-Agent'].to_s,
      client_tenant_id: client_tenant_id,
      lang: req_lang,
    )
    render_data(result)
  end

  # POST logout —— 从 Authorization 取 token 删 session
  def logout
    auth = request.headers['Authorization']
    LoginService.logout(auth[7..]) if auth && auth.start_with?('Bearer ')
    render_ok
  end

  def session_heartbeat
    render_data(@session_times)
  end

  # GET getInfo —— { user, roles, permissions }
  def get_info
    render_data(LoginService.get_info(current_user_id, lang: req_lang))
  end

  # GET getRouters —— 菜单树
  def get_routers
    render_data(LoginService.get_router_by_user(current_user_id))
  end
end
