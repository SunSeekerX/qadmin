# 角色管理控制器（薄壳）。端点/权限串逐字对齐 NestJS RoleController
class RoleController < ApplicationController
  before_action :authenticate!

  # POST system/role —— 新增
  def create
    require_permissions!('system:role:add')
    validate! do |v|
      v.object_body!
      v.required(:roleName); v.string(:roleName); v.length(:roleName, max: 30)
      v.required(:roleKey, allow_blank: false); v.string(:roleKey)
      v.required(:roleSort); v.number(:roleSort)
      v.required(:menuCheckStrictly)
      v.required(:deptCheckStrictly)
      v.required(:status); v.string(:status)
      v.required(:menuIds); v.array(:menuIds)
    end
    if RoleService.find_by_role_key(params[:roleKey])
      raise ApiException.new('角色权限字符已存在，请更换')
    end
    RoleService.add_or_update(role_params, current_user_name)
    render_ok
  end

  # GET system/role/list —— 分页查询
  def list
    require_permissions!('system:role:query')
    offset, limit = pagination
    rows, total = RoleService.list(
      role_name: params[:roleName], role_key: params[:roleKey], status: params[:status],
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET system/role/:roleId —— 角色详情
  def show
    require_permissions!('system:role:query')
    render_data(RoleService.find_by_id(params[:roleId]))
  end

  # PUT system/role —— 编辑
  def update
    require_permissions!('system:role:edit')
    validate! do |v|
      v.object_body!
      v.required(:roleId); v.number(:roleId, min: 1)
      v.string(:roleName); v.length(:roleName, max: 30)
      v.required(:roleKey, allow_blank: false); v.string(:roleKey)
      v.number(:roleSort)
      v.string(:status)
      v.array(:menuIds)
    end
    if RoleService.find_by_role_key(params[:roleKey], params[:roleId])
      raise ApiException.new('角色权限字符已存在，请更换')
    end
    RoleService.add_or_update(role_params, current_user_name)
    render_ok
  end

  # PUT system/role/dataScope —— 分配数据权限
  def data_scope
    require_permissions!('system:role:edit')
    RoleService.update_data_scope(role_params, current_user_name)
    render_ok
  end

  # DELETE system/role/:roleIds —— 删除（逗号分隔）
  def destroy
    require_permissions!('system:role:remove')
    RoleService.delete(params[:roleIds].to_s.split(','), current_user_name)
    render_ok
  end

  # PUT system/role/changeStatus —— 改变状态
  def change_status
    require_permissions!('system:role:edit')
    RoleService.change_status(params[:roleId], params[:status].to_s, current_user_name)
    render_ok
  end

  # GET system/role/authUser/allocatedList —— 角色下已分配用户
  def allocated_list
    require_permissions!('system:role:query')
    render_alloc_list(false)
  end

  # GET system/role/authUser/unallocatedList —— 角色下未分配用户
  def unallocated_list
    require_permissions!('system:role:query')
    render_alloc_list(true)
  end

  # PUT system/role/authUser/cancel —— 单个取消授权
  def cancel
    require_permissions!('system:role:edit')
    RoleService.cancel(params[:roleId], [params[:userId]])
    render_ok
  end

  # PUT system/role/authUser/cancelAll —— 批量取消授权
  def cancel_all
    require_permissions!('system:role:edit')
    RoleService.cancel(params[:roleId], params[:userIds].to_s.split(','))
    render_ok
  end

  # PUT system/role/authUser/selectAll —— 批量授权用户
  def select_all
    require_permissions!('system:role:edit')
    RoleService.select_all(params[:roleId], params[:userIds].to_s.split(','))
    render_ok
  end

  private

  def render_alloc_list(reverse)
    offset, limit = pagination
    rows, total = UserService.list(
      user_name: params[:userName], phonenumber: params[:phonenumber],
      role_id: params[:roleId], reverse: reverse, offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  def role_params
    params.permit(
      :roleId, :roleName, :roleKey, :roleSort, :dataScope, :status, :remark,
      :menuCheckStrictly, :deptCheckStrictly, menuIds: [], deptIds: []
    ).to_h
  end
end
