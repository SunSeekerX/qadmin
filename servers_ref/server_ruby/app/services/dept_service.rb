require 'json'

# 部门管理服务（CRUD + 树 + 角色数据权限选择）
# 逐字对齐 NestJS sys_dept.service.ts。AR 仅查询层，关联程序拼接，无 association
# 软删 del_flag '0'存在/'2'删除；mpath 物化路径；时间显式写 UTC
class DeptService
  class << self
    # 新增或编辑部门（mpath 物化路径维护 + 改父级刷新子孙前缀）
    def add_or_update(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      parent_mpath = ''
      parent_id = attrs['parentId']
      if parent_id && parent_id.to_i.positive?
        parent = find_by_id(parent_id)
        raise ApiException.new('父部门不存在') if parent.nil?

        parent_mpath = parent.mpath.to_s
      end
      parent_dept_id = parent_id && parent_id.to_i.positive? ? parent_id.to_i : nil

      dept_id = attrs['deptId']
      is_update = dept_id && dept_id.to_i.positive?
      old_mpath = nil
      now = Time.now.utc

      row = build_row(attrs, parent_dept_id)
      if is_update
        exist = find_by_id(dept_id)
        raise ApiException.new('部门不存在或不属于当前租户') if exist.nil?

        old_mpath = exist.mpath.to_s
        if parent_id && parent_id.to_i.positive? && ".#{parent_mpath}".include?(".#{dept_id}.")
          raise ApiException.new('不能将部门挂载到自身或其子部门下')
        end

        row[:tenant_id] = exist.tenant_id
        row[:update_by] = user_name
        row[:update_time] = now
      else
        row[:tenant_id] = TenantContext.required_tenant_id
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
      end

      ActiveRecord::Base.transaction do
        if is_update
          SysDept.where(dept_id: dept_id).update_all(row)
          saved_id = dept_id.to_i
        else
          dept = SysDept.new(row)
          dept.save!
          saved_id = dept.dept_id
        end
        new_mpath = "#{parent_mpath}#{saved_id}."
        SysDept.where(dept_id: saved_id).update_all(mpath: new_mpath)
        if is_update && old_mpath && !old_mpath.empty? && old_mpath != new_mpath
          SysDept.where('mpath LIKE ? AND dept_id != ?', "#{old_mpath}%", saved_id)
                 .update_all(["mpath = REPLACE(mpath, ?, ?)", old_mpath, new_mpath])
        end
      end
    end

    # 部门列表（含名称/状态过滤），返回扁平 raw（前端自行建树）
    def list(dept_name: nil, status: nil)
      q = SysDept.where(del_flag: '0')
      q = q.where('dept_name LIKE ?', "%#{dept_name}%") if dept_name && !dept_name.empty?
      q = q.where(status: status) if status && !status.empty?
      q = TenantContext.scope(q)
      q.order(order_num: :asc, create_time: :asc).map do |d|
        {
          'deptId' => d.dept_id, 'createTime' => d.create_time, 'deptName' => d.dept_name,
          'orderNum' => d.order_num, 'status' => d.status, 'parentId' => d.parent_dept_id || 0
        }
      end
    end

    def find_by_id(dept_id)
      TenantContext.scope(SysDept.where(dept_id: dept_id)).first
    end

    # 通过 id 查询原始数据（含 leader/phone/email），按租户 + 未删除
    def find_raw_by_id(dept_id)
      d = TenantContext.scope(SysDept.where(dept_id: dept_id, del_flag: '0')).first
      return nil if d.nil?

      {
        'deptId' => d.dept_id, 'createTime' => d.create_time, 'deptName' => d.dept_name,
        'orderNum' => d.order_num, 'status' => d.status, 'leader' => d.leader,
        'phone' => d.phone, 'email' => d.email, 'parentId' => d.parent_dept_id || 0
      }
    end

    # 查询除自己(含子树)外的部门列表
    def out_list(dept_id)
      q = SysDept.where(del_flag: '0').where.not("concat('.',mpath) like ?", "%.#{dept_id}.%")
      TenantContext.scope(q).order(order_num: :asc, create_time: :asc).map do |d|
        {
          'deptId' => d.dept_id, 'createTime' => d.create_time, 'deptName' => d.dept_name,
          'orderNum' => d.order_num, 'status' => d.status, 'parentId' => d.parent_dept_id || 0
        }
      end
    end

    def find_childs_by_parent_id(parent_id)
      TenantContext.scope(SysDept.where(del_flag: '0', parent_dept_id: parent_id)).to_a
    end

    # 软删除（标记 del_flag=2）
    def delete(dept_id, user_name)
      TenantContext.scope(SysDept.where(dept_id: dept_id))
                   .update_all(del_flag: '2', update_by: user_name, update_time: Time.now.utc)
    end

    # 部门树（数据权限过滤，仅 createBy 为本租户用户的部门）
    def treeselect_by_org(data_scope_sql)
      q = SysDept.select('sys_dept.dept_id AS node_id, sys_dept.dept_name AS label, sys_dept.parent_dept_id AS parent_node_id')
                 .joins("INNER JOIN sys_user ON sys_dept.create_by = sys_user.user_name")
                 .where('sys_dept.del_flag' => '0')
      q = TenantContext.scope(q, column: 'sys_dept.tenant_id')
      q = q.where(data_scope_sql) if data_scope_sql
      # 别名不用 id（AR .id/read_attribute(:id) 恒解析为主键属性 dept_id，SELECT 无该属性名时返回 nil，
      # 会让 Tree.build 因全 nil id 无限递归）。改用 node_id/parent_node_id 别名直读
      rows = q.map { |r| { 'id' => r.read_attribute(:node_id), 'label' => r.read_attribute(:label), 'parentId' => r.read_attribute(:parent_node_id) } }
      Tree.build(rows)
    end

    # 部门树（无数据权限过滤）
    def treeselect
      q = SysDept.where(del_flag: '0')
      q = TenantContext.scope(q)
      rows = q.map { |d| { 'id' => d.dept_id, 'label' => d.dept_name, 'parentId' => d.parent_dept_id } }
      Tree.build(rows)
    end

    # 角色已分配的部门 id（数据权限对话框回显）
    def checked_keys(role_id)
      q = SysDept.select('sys_dept.dept_id AS dept_id')
                 .joins("INNER JOIN sys_role_dept ON sys_role_dept.dept_id = sys_dept.dept_id")
                 .joins("INNER JOIN sys_role ON sys_role.role_id = sys_role_dept.role_id AND sys_role.del_flag = '0'")
                 .where('sys_role_dept.role_id' => role_id, 'sys_dept.del_flag' => '0')
      q = TenantContext.scope(q, column: 'sys_dept.tenant_id')
      q.map(&:dept_id)
    end

    # 通过 id 数组查询（按租户 + 未删除）
    def list_by_id_arr(dept_id_arr)
      return [] if dept_id_arr.nil? || dept_id_arr.empty?

      TenantContext.scope(SysDept.where(dept_id: dept_id_arr, del_flag: '0')).to_a
    end

    # 通过 id 数组查询，只取最后一级（父子联动排除父级）
    def list_by_id_arr_filter(dept_id_arr)
      return [] if dept_id_arr.nil? || dept_id_arr.empty?

      all = list_by_id_arr(dept_id_arr)
      all.reject do |dept|
        all.any? { |other| other.dept_id != dept.dept_id && ".#{other.mpath}".include?(".#{dept.dept_id}.") }
      end
    end

    private

    # 组装写入列（白名单，防注入未知列）
    def build_row(attrs, parent_dept_id)
      {
        dept_name: attrs['deptName'], order_num: attrs['orderNum'] || 0,
        leader: attrs['leader'], phone: attrs['phone'], email: attrs['email'],
        status: attrs['status'] || '0', parent_dept_id: parent_dept_id
      }.compact
    end
  end
end
