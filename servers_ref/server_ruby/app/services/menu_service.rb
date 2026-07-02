require 'json'

# 菜单管理服务（CRUD + 树 + 角色菜单选择）
# 逐字对齐 NestJS sys_menu.service.ts。无软删（菜单物理删除），无租户隔离
# 编辑菜单后失效相关角色用户登录态（子树范围）
class MenuService
  class << self
    # 新增或编辑菜单（mpath 物化路径维护 + 改父级刷新子孙）
    def add_or_update(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      parent_mpath = ''
      parent_id = attrs['parentId']
      if parent_id && parent_id.to_i.positive?
        parent = find_by_id(parent_id)
        raise ApiException.new('父菜单不存在') if parent.nil?

        parent_mpath = parent.mpath.to_s
      end
      parent_menu_id = parent_id && parent_id.to_i.positive? ? parent_id.to_i : nil

      menu_id = attrs['menuId']
      is_update = menu_id && menu_id.to_i.positive?
      old_mpath = nil
      now = Time.now.utc

      row = build_row(attrs, parent_menu_id)
      if is_update
        existing = find_by_id(menu_id)
        old_mpath = existing&.mpath.to_s
        if parent_id && parent_id.to_i.positive? && ".#{parent_mpath}".include?(".#{menu_id}.")
          raise ApiException.new('不能将菜单挂载到自身或其子菜单下')
        end

        row[:update_by] = user_name
        row[:update_time] = now
      else
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
      end

      ActiveRecord::Base.transaction do
        if is_update
          SysMenu.where(menu_id: menu_id).update_all(row)
          saved_id = menu_id.to_i
        else
          menu = SysMenu.new(row)
          menu.save!
          saved_id = menu.menu_id
        end
        new_mpath = "#{parent_mpath}#{saved_id}."
        SysMenu.where(menu_id: saved_id).update_all(mpath: new_mpath)
        if is_update && old_mpath && !old_mpath.empty? && old_mpath != new_mpath
          SysMenu.where('mpath LIKE ? AND menu_id != ?', "#{old_mpath}%", saved_id)
                 .update_all(["mpath = REPLACE(mpath, ?, ?)", old_mpath, new_mpath])
        end
      end

      SessionCache.clear_batch(user_ids_by_menu_id(menu_id)) if is_update
    end

    # 菜单列表（名称/状态过滤）
    def list(menu_name: nil, status: nil)
      q = SysMenu.all
      q = q.where('menu_name LIKE ?', "%#{menu_name}%") if menu_name && !menu_name.empty?
      q = q.where(status: status) if status && !status.empty?
      q.order(order_num: :asc, create_time: :asc).map { |m| list_row(m) }
    end

    def find_by_id(menu_id)
      SysMenu.where(menu_id: menu_id).first
    end

    # 通过 id 查询原始数据（编辑回显，含全部表单字段）
    def find_raw_by_id(menu_id)
      m = SysMenu.where(menu_id: menu_id).first
      return nil if m.nil?

      list_row(m).merge(
        'isFrame' => m.is_frame, 'isCache' => m.is_cache, 'visible' => m.visible,
        'path' => m.path, 'query' => m.query
      )
    end

    # 查询除自己(含子树)外的所有菜单
    def out_list(menu_id)
      SysMenu.where.not("concat('.',mpath) like ?", "%.#{menu_id}.%")
             .order(order_num: :asc, create_time: :asc).map { |m| list_row(m) }
    end

    def find_childs_by_parent_id(parent_id)
      SysMenu.where(parent_menu_id: parent_id).to_a
    end

    # 删除菜单（物理删除 + 解绑角色关联），失效相关用户登录态
    def delete(menu_id)
      menu = SysMenu.where(menu_id: menu_id).first
      return if menu.nil?

      affected = user_ids_by_menu_id(menu_id)
      RawSql.delete('DELETE FROM sys_role_menu WHERE menu_id = ?', [menu_id])
      SysMenu.where(menu_id: menu_id).delete_all
      SessionCache.clear_batch(affected)
    end

    # 通过 id 数组查询
    def list_by_id_arr(menu_id_arr)
      return [] if menu_id_arr.nil? || menu_id_arr.empty?

      SysMenu.where(menu_id: menu_id_arr).to_a
    end

    # 菜单树（id/label/parentId）。租户套餐裁剪由调用侧（角色/套餐对话框）暂不实现，全量返回
    def treeselect
      rows = SysMenu.order(order_num: :asc).map do |m|
        { 'id' => m.menu_id, 'label' => m.menu_name, 'parentId' => m.parent_menu_id }
      end
      Tree.build(rows)
    end

    # 角色已分配菜单 id（菜单对话框回显，父子联动时排除父级）
    def checked_keys(role_id)
      rows = SysMenu.select('sys_menu.menu_id AS menu_id, sys_menu.mpath AS mpath, sys_role.menu_check_strictly AS menu_check_strictly')
                    .joins("INNER JOIN sys_role_menu ON sys_role_menu.menu_id = sys_menu.menu_id")
                    .joins("INNER JOIN sys_role ON sys_role.role_id = sys_role_menu.role_id AND sys_role.del_flag = '0'")
                    .where('sys_role_menu.role_id' => role_id)
                    .map { |r| { menu_id: r.menu_id, mpath: r.mpath.to_s, strict: r.menu_check_strictly } }
      strict = rows.first && rows.first[:strict]
      if strict
        rows = rows.reject do |menu|
          rows.any? { |sub| menu[:menu_id] != sub[:menu_id] && ".#{sub[:mpath]}".include?(".#{menu[:menu_id]}.") }
        end
      end
      rows.map { |r| r[:menu_id] }
    end

    # ========== 登录链路（getInfo / getRouters 复用，勿删） ==========

    # 角色数组 -> 全部权限标识去重（admin 在上层走 *:*:* 旁路，不进此方法）
    def get_all_permissions_by_roles(role_ids)
      return [] if role_ids.empty?

      rows = SysMenu
             .joins("JOIN sys_role_menu ON sys_menu.menu_id = sys_role_menu.menu_id")
             .joins("JOIN sys_role ON sys_role.role_id = sys_role_menu.role_id")
             .where('sys_role.del_flag' => '0', 'sys_role.status' => '0')
             .where('sys_role.role_id' => role_ids)
             .where.not('sys_menu.perms' => nil)
             .where.not('sys_menu.perms' => '')
             .distinct
             .pluck('sys_menu.perms')
      rows.uniq
    end

    # 角色 -> 前端路由树（对齐 NestJS getMenuList + createRouterTree）
    def get_menu_list(is_admin, role_ids)
      q = SysMenu.where(menu_type: %w[M C])
      unless is_admin
        return [] if role_ids.empty?

        q = q.joins("JOIN sys_role_menu ON sys_menu.menu_id = sys_role_menu.menu_id")
             .joins("JOIN sys_role ON sys_role.role_id = sys_role_menu.role_id")
             .where('sys_role.del_flag' => '0', 'sys_role.status' => '0')
             .where('sys_role.role_id' => role_ids)
      end
      rows = q.order('sys_menu.order_num').to_a

      disabled = SysMenu.where(status: '1').pluck(:menu_id).map(&:to_s).to_set

      seen = {}
      menus = []
      rows.each do |r|
        next if seen[r.menu_id]

        seen[r.menu_id] = true
        segments = (r.mpath || '').split('.').reject(&:empty?)
        next if segments.any? { |s| disabled.include?(s) }

        menus << {
          'menuId' => r.menu_id, 'menuName' => r.menu_name, 'orderNum' => r.order_num, 'status' => r.status,
          'perms' => r.perms, 'icon' => r.icon, 'component' => r.component, 'menuType' => r.menu_type,
          'isFrame' => r.is_frame, 'isCache' => r.is_cache, 'visible' => r.visible, 'path' => r.path || '',
          'query' => r.query, 'parentId' => r.parent_menu_id || 0
        }
      end

      menu_tree_list = []
      Tree.build(menus, 'menuId', 'parentId').each do |item|
        next unless (item['parentId'] || 0).to_i.zero?

        if item['menuType'] == 'C'
          menu_tree_list << { 'component' => 'Layout', 'hidden' => false, 'path' => '/', 'visible' => '0', 'children' => [item] }
        else
          item['path'] = "/#{item['path']}"
          menu_tree_list << item
        end
      end
      create_router_tree(menu_tree_list)
    end

    private

    def first_to_upper(path)
      s = path.to_s.sub(%r{^/}, '').strip
      return '' if s.empty?

      low = s.downcase
      low[0].upcase + low[1..]
    end

    def create_router_tree(items)
      items.map do |item|
        path = item['path'] || ''
        menu_type = item['menuType']
        is_frame = item['isFrame']
        is_cache = item['isCache']
        router = {}
        name = first_to_upper(path)
        router['name'] = name unless name.empty?
        router['hidden'] = item['visible'] != '0'
        router['redirect'] = 'noRedirect' if menu_type == 'M' && is_frame.to_i == 1
        router['component'] = if menu_type == 'M'
                                path.include?('/') ? 'Layout' : 'ParentView'
                              else
                                item['component']
                              end
        router['alwaysShow'] = true if menu_type == 'M'
        router['path'] = path
        router['meta'] = {
          'title' => item['menuName'],
          'icon' => item['icon'],
          'noCache' => is_cache.to_s != '0',
          'link' => is_frame.to_i.zero? ? item['component'] : nil
        }
        router['children'] = create_router_tree(item['children']) if item['children'] && !item['children'].empty?
        router
      end
    end

    # 持有该菜单(含子树)的角色下所有用户 id（菜单变更失效登录态用）
    def user_ids_by_menu_id(menu_id)
      rows = RawSql.query(
        "SELECT DISTINCT ur.user_id FROM sys_menu m
         JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
         JOIN sys_user_role ur ON ur.role_id = rm.role_id
         WHERE m.menu_id = ? OR concat('.', m.mpath) LIKE ?",
        [menu_id, "%.#{menu_id}.%"]
      )
      rows.map { |r| r['user_id'] }
    end

    def list_row(m)
      {
        'menuId' => m.menu_id, 'createTime' => m.create_time, 'menuName' => m.menu_name,
        'orderNum' => m.order_num, 'status' => m.status, 'perms' => m.perms, 'icon' => m.icon,
        'component' => m.component, 'menuType' => m.menu_type, 'parentId' => m.parent_menu_id || 0
      }
    end

    # 组装写入列（白名单）
    def build_row(attrs, parent_menu_id)
      {
        menu_name: attrs['menuName'], order_num: attrs['orderNum'],
        path: attrs['path'] || '', component: attrs['component'], query: attrs['query'],
        is_frame: attrs['isFrame'].nil? ? 1 : attrs['isFrame'], is_cache: attrs['isCache'].nil? ? '0' : attrs['isCache'],
        menu_type: attrs['menuType'], visible: attrs['visible'] || '0', status: attrs['status'] || '0',
        perms: attrs['perms'], icon: attrs['icon'] || '#', parent_menu_id: parent_menu_id
      }.reject { |_, v| v.nil? }
    end
  end
end
