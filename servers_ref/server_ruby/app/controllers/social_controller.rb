# 社交登录控制器（薄壳）。端点/权限串逐字对齐 NestJS SocialController
# authorize-url/login 公开；bind/unbind/my-binds/client 需登录态
class SocialController < ApplicationController
  before_action :authenticate!, except: %i[authorize_url login]

  # GET system/social/authorize-url —— 获取授权跳转地址（公开）
  def authorize_url
    render_data(SocialService.build_authorize_url(params[:type], params[:redirectUri], params[:state]))
  end

  # POST system/social/login —— 社交登录（公开）：未绑定返回 {bound:false}，已绑定发令牌 {token}
  # 令牌嵌 data（对齐 NestJS ResponseTransformInterceptor 把 {token} 包进 AjaxResult.data）
  def login
    user_id = SocialService.resolve_login_user(params[:type], params[:code], params[:redirectUri])
    return render_data({ bound: false }) unless user_id

    render_data(SocialService.issue_token_for_social(user_id, ip: client_ip, lang: req_lang))
  end

  # POST system/social/bind —— 绑定第三方账号到当前用户
  def bind
    SocialService.bind(current_user_id, params[:type], params[:code], params[:redirectUri])
    render_ok
  end

  # DELETE system/social/unbind/:type —— 解绑第三方账号
  def unbind
    SocialService.unbind(current_user_id, params[:type])
    render_ok
  end

  # GET system/social/my-binds —— 我的社交绑定列表
  def my_binds
    render_data(SocialService.my_binds(current_user_id))
  end

  # ========== 客户端配置 ==========

  # GET system/social/client/list —— 分页查询客户端
  def client_list
    require_permissions!('system:social-client:query')
    offset, limit = pagination
    rows, total = SocialService.client_list(name: params[:name], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/social/client/:id —— 客户端详情
  def client_detail
    require_permissions!('system:social-client:query')
    render_data(SocialService.find_client_by_id(params[:id]))
  end

  # POST system/social/client —— 新增客户端
  def add_client
    require_permissions!('system:social-client:add')
    validate! do |v|
      v.object_body!
      v.required(:type); v.string(:type)
      v.required(:clientId); v.string(:clientId)
      v.required(:clientSecret); v.string(:clientSecret)
      v.required(:authorizeUrl); v.string(:authorizeUrl)
      v.required(:tokenUrl); v.string(:tokenUrl)
      v.required(:userInfoUrl); v.string(:userInfoUrl)
    end
    SocialService.add_client(client_params)
    render_ok
  end

  # PUT system/social/client —— 编辑客户端
  def update_client
    require_permissions!('system:social-client:edit')
    SocialService.update_client(client_params)
    render_ok
  end

  # DELETE system/social/client/:ids —— 删除客户端（逗号分隔）
  def delete_client
    require_permissions!('system:social-client:remove')
    SocialService.delete_client(params[:ids].to_s.split(','))
    render_ok
  end

  private

  def client_params
    params.permit(
      :id, :name, :type, :clientId, :clientSecret, :authorizeUrl, :tokenUrl, :userInfoUrl,
      :scope, :openidField, :nicknameField, :avatarField, :status, :remark
    ).to_h
  end
end
