# 租户套餐管理控制器（薄壳）。端点/权限串逐字对齐 NestJS TenantPackageController
# 全端点需鉴权 + 平台超管；套餐增删改的权限串复用 system:tenant:*（对齐 NestJS）
class TenantPackageController < ApplicationController
  before_action :authenticate!
  before_action :require_platform_admin!

  # GET system/tenant-package/enabled-list —— 启用套餐列表（新增/编辑租户下拉）
  def enabled_list
    render_data(TenantPackageService.list_enabled)
  end

  # GET system/tenant-package/list —— 分页查询套餐
  def list
    require_permissions!('system:tenant:query')
    offset, limit = pagination
    rows, total = TenantPackageService.list(name: params[:name], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/tenant-package/:id —— 套餐详情
  def show
    require_permissions!('system:tenant:query')
    pkg = TenantPackageService.find_by_id(params[:id])
    render_data(pkg && package_detail(pkg))
  end

  # POST system/tenant-package —— 新增套餐
  def create
    require_permissions!('system:tenant:add')
    validate! do |v|
      v.object_body!
      v.required(:name); v.string(:name)
      v.required(:menuIds); v.array(:menuIds)
    end
    TenantPackageService.add_package(package_params)
    render_ok
  end

  # PUT system/tenant-package —— 编辑套餐（菜单变更级联更新该套餐下租户角色权限）
  def update
    require_permissions!('system:tenant:edit')
    TenantPackageService.update_package(
      package_params,
      on_menu_change: ->(package_id, menu_ids) { TenantService.on_package_menu_change(package_id, menu_ids) }
    )
    render_ok
  end

  # DELETE system/tenant-package/:ids —— 删除套餐（删前校验无租户在用）
  def destroy
    require_permissions!('system:tenant:remove')
    TenantPackageService.delete(
      params[:ids].to_s.split(',').map(&:to_i), current_user_name,
      count_in_use: ->(package_id) { TenantService.count_by_package_id(package_id) }
    )
    render_ok
  end

  private

  def package_detail(pkg)
    {
      'packageId' => pkg.package_id, 'name' => pkg.name, 'status' => pkg.status,
      'menuIds' => TenantPackageService.menu_ids_of(pkg), 'createTime' => pkg.create_time, 'updateTime' => pkg.update_time,
      'createBy' => pkg.create_by, 'updateBy' => pkg.update_by, 'remark' => pkg.remark
    }
  end

  def package_params
    params.permit(:packageId, :name, :status, :remark, menuIds: []).to_h
  end
end
