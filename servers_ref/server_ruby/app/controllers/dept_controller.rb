# 部门管理控制器（薄壳）。端点/权限串逐字对齐 NestJS DeptController
class DeptController < ApplicationController
  before_action :authenticate!

  # POST system/dept —— 新增
  def create
    require_permissions!('system:dept:add')
    validate! do |v|
      v.object_body!
      v.required(:deptName); v.string(:deptName)
      v.required(:orderNum); v.number(:orderNum)
      v.required(:status); v.string(:status)
      v.required(:parentId); v.number(:parentId)
    end
    DeptService.add_or_update(dept_params, current_user_name)
    render_ok
  end

  # GET system/dept/list —— 部门列表（扁平）
  def list
    require_permissions!('system:dept:query')
    render_data(DeptService.list(dept_name: params[:deptName], status: params[:status]))
  end

  # GET system/dept/treeselect —— 部门树（数据权限过滤，用户表单复用）
  def treeselect
    require_permissions!(%w[system:dept:query system:user:add system:user:edit])
    scope_sql = data_scope_sql(dept_alias: 'sys_dept', user_alias: 'sys_user')
    render_data(DeptService.treeselect_by_org(scope_sql))
  end

  # GET system/dept/:deptId —— 部门详情
  def show
    require_permissions!('system:dept:query')
    render_data(DeptService.find_raw_by_id(params[:deptId]))
  end

  # GET system/dept/list/exclude/:deptId —— 除自己(含子树)外列表
  def out_list
    require_permissions!('system:dept:query')
    render_data(DeptService.out_list(params[:deptId]))
  end

  # PUT system/dept —— 修改
  def update
    require_permissions!('system:dept:edit')
    DeptService.add_or_update(dept_params, current_user_name)
    render_ok
  end

  # DELETE system/dept/:deptId —— 删除（有子部门则拒绝）
  def destroy
    require_permissions!('system:dept:remove')
    childs = DeptService.find_childs_by_parent_id(params[:deptId])
    raise ApiException.new('该部门下还存在其他部门，无法删除') if childs && !childs.empty?

    DeptService.delete(params[:deptId], current_user_name)
    render_ok
  end

  # GET system/dept/roleDeptTreeselect/:roleId —— 角色部门树 + 选中项
  def role_dept_treeselect
    require_permissions!(%w[system:role:query system:dept:query])
    render_data({ depts: DeptService.treeselect, checkedKeys: DeptService.checked_keys(params[:roleId]) })
  end

  private

  def dept_params
    params.permit(
      :deptId, :deptName, :orderNum, :leader, :phone, :email, :status, :parentId
    ).to_h
  end
end
