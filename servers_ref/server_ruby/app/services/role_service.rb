require 'json'

# 角色管理服务（CRUD + 数据权限分配 + 角色用户授权）
# 逐字对齐 NestJS sys_role.service.ts。软删 del_flag；关联表 delete+insert；批量 IN 一条 SQL
# 超管角色(role_key=admin / role_id=1)受保护：禁改/删/授权成员
class RoleService
  class << self
    def conn = ActiveRecord::Base.connection

    # 新增或编辑角色（关联菜单 delete+insert），编辑后失效相关用户登录态
    def add_or_update(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      menu_ids = (attrs['menuIds'] || []).map(&:to_i)
      menu_arr = MenuService.list_by_id_arr(menu_ids)
      role_id = attrs['roleId']
      is_update = role_id && role_id.to_i.positive?
      now = Time.now.utc

      row = build_row(attrs)
      if is_update
        exist = find_by_id(role_id)
        raise ApiException.new('角色不存在或不属于当前租户') if exist.nil?

        assert_not_super_admin(exist)
        row[:tenant_id] = exist.tenant_id
        row[:update_by] = user_name
        row[:update_time] = now
      else
        row[:tenant_id] = TenantContext.required_tenant_id
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
      end

      ActiveRecord::Base.transaction do
        saved_id = if is_update
                     SysRole.where(role_id: role_id).update_all(row)
                     role_id.to_i
                   else
                     role = SysRole.new(row)
                     role.save!
                     role.role_id
                   end
        RawSql.delete('DELETE FROM sys_role_menu WHERE role_id = ?', [saved_id])
        insert_pairs('sys_role_menu', 'role_id', 'menu_id', saved_id, menu_arr.map(&:menu_id))
      end

      SessionCache.clear_batch(user_ids_by_role_ids([role_id.to_i])) if is_update
    end

    # 分页查询角色
    def list(role_name: nil, role_key: nil, status: nil, offset: 0, limit: 0)
      q = SysRole.where(del_flag: '0')
      q = TenantContext.scope(q)
      q = q.where('role_name LIKE ?', "%#{role_name}%") if role_name && !role_name.empty?
      q = q.where('role_key LIKE ?', "%#{role_key}%") if role_key && !role_key.empty?
      q = q.where(status: status) if status && !status.empty?
      q = q.order(role_sort: :asc, create_time: :asc)
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |r| role_row(r) }
      [rows, total]
    end

    def find_by_id(role_id)
      TenantContext.scope(SysRole.where(role_id: role_id)).first
    end

    # 通过权限字符查询（当前租户内未删除行，用于查重）
    # 编辑时传 exclude_role_id 排除自身，避免不改 key 也撞自己
    def find_by_role_key(role_key, exclude_role_id = nil)
      q = TenantContext.scope(SysRole.where(role_key: role_key, del_flag: '0'))
      q = q.where.not(role_id: exclude_role_id.to_i) if exclude_role_id
      q.first
    end

    # 通过 id 数组软删除，失效相关用户登录态
    def delete(role_id_arr, user_name)
      ids = role_id_arr.map(&:to_i)
      list_by_id_arr(ids).each { |r| assert_not_super_admin(r) }
      affected = user_ids_by_role_ids(ids)
      result = TenantContext.scope(SysRole.where(role_id: ids))
                            .update_all(del_flag: '2', update_by: user_name, update_time: Time.now.utc)
      SessionCache.clear_batch(affected)
      result
    end

    # 分配数据权限（关联部门 delete+insert）
    def update_data_scope(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      role_id = attrs['roleId'].to_i
      exist = find_by_id(role_id)
      raise ApiException.new('角色不存在或不属于当前租户') if exist.nil?

      assert_not_super_admin(exist)
      dept_ids = (attrs['deptIds'] || []).map(&:to_i)
      unless dept_ids.empty?
        owned = DeptService.list_by_id_arr(dept_ids)
        raise ApiException.new('存在不属于当前租户的部门，操作被拒绝') if owned.length != dept_ids.length
      end
      dept_arr = if attrs['deptCheckStrictly']
                   DeptService.list_by_id_arr_filter(dept_ids)
                 else
                   DeptService.list_by_id_arr(dept_ids)
                 end

      ActiveRecord::Base.transaction do
        SysRole.where(role_id: role_id).update_all(
          data_scope: attrs['dataScope'], update_by: user_name, update_time: Time.now.utc
        )
        RawSql.delete('DELETE FROM sys_role_dept WHERE role_id = ?', [role_id])
        insert_pairs('sys_role_dept', 'role_id', 'dept_id', role_id, dept_arr.map(&:dept_id))
      end
      SessionCache.clear_batch(user_ids_by_role_ids([role_id]))
    end

    def list_by_id_arr(id_arr)
      return [] if id_arr.nil? || id_arr.empty?

      TenantContext.scope(SysRole.where(role_id: id_arr, del_flag: '0')).to_a
    end

    # 更改角色状态
    def change_status(role_id, status, update_by)
      exist = find_by_id(role_id)
      raise ApiException.new('角色不存在或不属于当前租户') if exist.nil?

      assert_not_super_admin(exist)
      result = TenantContext.scope(SysRole.where(role_id: role_id))
                            .update_all(status: status, update_by: update_by, update_time: Time.now.utc)
      SessionCache.clear_batch(user_ids_by_role_ids([role_id.to_i]))
      result
    end

    # 取消角色下用户（关联表删除 IN 一条 SQL）
    def cancel(role_id, user_id_arr)
      assert_role_and_users_same_tenant(role_id, user_id_arr)
      assert_not_super_admin_role_id(role_id)
      ids = user_id_arr.map(&:to_i)
      unless ids.empty?
        placeholders = ids.map { '?' }.join(',')
        RawSql.delete(
          "DELETE FROM sys_user_role WHERE role_id = ? AND user_id IN (#{placeholders})",
          [role_id.to_i, *ids]
        )
      end
      SessionCache.clear_batch(ids)
    end

    # 给角色添加用户
    def select_all(role_id, user_id_arr)
      assert_role_and_users_same_tenant(role_id, user_id_arr)
      assert_not_super_admin_role_id(role_id)
      ids = user_id_arr.map(&:to_i)
      insert_pairs('sys_user_role', 'user_id', 'role_id', role_id.to_i, ids, reverse: true)
      SessionCache.clear_batch(ids)
    end

    private

    # 查这些角色下所有用户 id（去重）
    def user_ids_by_role_ids(role_id_arr)
      return [] if role_id_arr.empty?

      placeholders = role_id_arr.map { '?' }.join(',')
      rows = RawSql.query(
        "SELECT DISTINCT ur.user_id FROM sys_user_role ur WHERE ur.role_id IN (#{placeholders})",
        role_id_arr
      )
      rows.map { |r| r['user_id'] }
    end

    # 批量插入关联表（值对去重；reverse=true 时第二列为固定 id）
    # 列顺序固定字面量（非用户输入），值用占位符防注入
    def insert_pairs(table, col_a, col_b, fixed_id, other_ids, reverse: false)
      return if other_ids.nil? || other_ids.empty?

      values = other_ids.map { '(?, ?)' }.join(',')
      params = other_ids.flat_map { |id| reverse ? [id, fixed_id] : [fixed_id, id] }
      RawSql.insert("INSERT INTO #{table} (#{col_a}, #{col_b}) VALUES #{values}", params)
    end

    def assert_not_super_admin(role)
      if role && (role.role_key == 'admin' || role.role_id.to_i == 1)
        raise ApiException.new('超级管理员角色受保护，不允许修改或删除')
      end
    end

    def assert_not_super_admin_role_id(role_id)
      role = TenantContext.run_ignore { SysRole.where(role_id: role_id).select(:role_id, :role_key).first }
      assert_not_super_admin(role) if role
    end

    def assert_role_and_users_same_tenant(role_id, user_id_arr)
      return if TenantContext.ignore?

      tenant_id = TenantContext.tenant_id
      return if tenant_id.nil?

      role = TenantContext.run_ignore { SysRole.where(role_id: role_id).first }
      raise ApiException.new('角色不存在或不属于当前租户') if role.nil? || role.tenant_id != tenant_id

      ids = user_id_arr.map(&:to_i)
      return if ids.empty?

      count = SysUser.where(user_id: ids, tenant_id: tenant_id).count
      raise ApiException.new('存在不属于当前租户的用户，操作被拒绝') if count != ids.length
    end

    def role_row(r)
      {
        'roleId' => r.role_id, 'roleName' => r.role_name, 'roleKey' => r.role_key,
        'roleSort' => r.role_sort, 'dataScope' => r.data_scope, 'status' => r.status,
        'createTime' => r.create_time, 'createBy' => r.create_by, 'remark' => r.remark
      }
    end

    # 组装写入列（白名单）
    def build_row(attrs)
      {
        role_name: attrs['roleName'], role_key: attrs['roleKey'], role_sort: attrs['roleSort'],
        data_scope: attrs['dataScope'] || '1',
        menu_check_strictly: bool_col(attrs['menuCheckStrictly'], true),
        dept_check_strictly: bool_col(attrs['deptCheckStrictly'], true),
        status: attrs['status'], remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end

    def bool_col(val, default)
      return default if val.nil?

      val ? 1 : 0
    end
  end
end
