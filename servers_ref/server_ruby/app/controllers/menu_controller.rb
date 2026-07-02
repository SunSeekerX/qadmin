# 菜单管理控制器（薄壳）。端点/权限串逐字对齐 NestJS MenuController
class MenuController < ApplicationController
  before_action :authenticate!

  # POST system/menu —— 新增
  def create
    require_permissions!('system:menu:add')
    validate! do |v|
      v.object_body!
      v.required(:menuName); v.string(:menuName)
      v.required(:orderNum); v.number(:orderNum)
      v.required(:menuType); v.string(:menuType)
      v.required(:parentId); v.number(:parentId)
    end
    MenuService.add_or_update(menu_params, current_user_name)
    render_ok
  end

  # GET system/menu/list —— 菜单列表（扁平）
  def list
    require_permissions!('system:menu:query')
    render_data(MenuService.list(menu_name: params[:menuName], status: params[:status]))
  end

  # GET system/menu/treeselect —— 菜单树（角色分配/租户套餐对话框复用）
  def treeselect
    require_permissions!(%w[system:menu:query system:role:query system:tenant:add system:tenant:edit])
    render_data(MenuService.treeselect)
  end

  # GET system/menu/:menuId —— 菜单详情
  def show
    require_permissions!('system:menu:query')
    render_data(MenuService.find_raw_by_id(params[:menuId]))
  end

  # GET system/menu/list/exclude/:menuId —— 除自己(含子树)外列表
  def out_list
    require_permissions!('system:menu:query')
    render_data(MenuService.out_list(params[:menuId]))
  end

  # PUT system/menu —— 修改
  def update
    require_permissions!('system:menu:edit')
    MenuService.add_or_update(menu_params, current_user_name)
    render_ok
  end

  # DELETE system/menu/:menuId —— 删除（有子菜单则拒绝）
  def destroy
    require_permissions!('system:menu:remove')
    childs = MenuService.find_childs_by_parent_id(params[:menuId])
    raise ApiException.new('该菜单下还存在其他菜单，无法删除') if childs && !childs.empty?

    MenuService.delete(params[:menuId])
    render_ok
  end

  # GET system/menu/roleMenuTreeselect/:roleId —— 角色菜单树 + 选中项
  def role_menu_treeselect
    require_permissions!(%w[system:role:query system:menu:query])
    render_data({ menus: MenuService.treeselect, checkedKeys: MenuService.checked_keys(params[:roleId]) })
  end

  private

  def menu_params
    params.permit(
      :menuId, :menuName, :orderNum, :path, :component, :query, :isFrame, :isCache,
      :menuType, :visible, :status, :perms, :icon, :parentId
    ).to_h
  end
end
