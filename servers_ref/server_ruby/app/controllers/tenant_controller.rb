# 租户管理控制器（薄壳）。端点/权限串逐字对齐 NestJS TenantController
# 公开端点（登录前下拉/注册）不鉴权；管理端点需鉴权 + 平台超管 + 权限串
# register 严格限流（防滥用）由部署层/前置中间件兜底，本端记为已知差异
class TenantController < ApplicationController
  before_action :authenticate!, except: %i[simple_list get_id_by_website get_id_by_name register]
  before_action :require_platform_admin!, except: %i[simple_list get_id_by_website get_id_by_name register]

  # GET system/tenant/simple-list —— 启用租户列表（登录下拉，公开）
  def simple_list
    render_data(TenantService.simple_list)
  end

  # GET system/tenant/get-id-by-website —— 按域名取租户编号（公开，须先于 :id）
  def get_id_by_website
    render_data(TenantService.tenant_id_by_website(params[:website].to_s))
  end

  # GET system/tenant/get-id-by-name —— 按租户名取租户编号（公开，须先于 :id）
  def get_id_by_name
    render_data(TenantService.tenant_id_by_name(params[:name].to_s))
  end

  # POST system/tenant/register —— 租户自助注册（公开，图形验证码）
  def register
    TenantService.register_tenant(register_params, lang: req_lang)
    render_ok
  end

  # GET system/tenant/list —— 分页查询租户
  def list
    require_permissions!('system:tenant:query')
    offset, limit = pagination
    rows, total = TenantService.list(name: params[:name], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/tenant/:id —— 租户详情
  def show
    require_permissions!('system:tenant:query')
    render_data(TenantService.find_by_id(params[:id]))
  end

  # POST system/tenant —— 新增租户
  def create
    require_permissions!('system:tenant:add')
    TenantService.create_tenant(tenant_params, current_user_name)
    render_ok
  end

  # PUT system/tenant —— 编辑租户
  def update
    require_permissions!('system:tenant:edit')
    TenantService.update_tenant(tenant_params, current_user_name)
    render_ok
  end

  # DELETE system/tenant/:ids —— 删除租户（逗号分隔）
  def destroy
    require_permissions!('system:tenant:remove')
    TenantService.delete_tenant(params[:ids].to_s.split(','), current_user_name)
    render_ok
  end

  private

  def tenant_params
    params.permit(:tenantId, :name, :contactName, :contactMobile, :website, :status,
                  :packageId, :expireTime, :accountCount, :username, :password, :remark).to_h
  end

  def register_params
    params.permit(:uuid, :code, :name, :contactName, :contactMobile, :username, :password).to_h
  end
end
