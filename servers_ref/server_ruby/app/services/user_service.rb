# 用户查询服务（登录/鉴权所需）。AR 仅查询层，关联在代码里拼，无 association
# 逐行对齐 NestJS sys_user.service.ts 的登录相关方法 / PHP UserService.php
# 注意：登录态查询在鉴权前调用，无活动租户上下文；本骨架按 client_tenant_id 显式过滤
class UserService
  class << self
    # 登录用：按用户名取用户（排除停用/删除），含 password/salt，按租户过滤
    # 返回 Hash（字符串键，含 password），未命中 nil
    def find_one_by_username(username, tenant_id: nil)
      q = SysUser.where(user_name: username, del_flag: '0', status: '0')
      q = q.where(tenant_id: tenant_id) if Env.tenant_enable? && !tenant_id.nil?
      row = q.first
      row&.attributes
    end

    # id 查用户（含 allow_multi_session，多会话判定用）
    def find_by_id(user_id, tenant_id: nil)
      q = SysUser.where(user_id: user_id)
      q = q.where(tenant_id: tenant_id) if Env.tenant_enable? && !tenant_id.nil?
      row = q.first
      row&.attributes
    end

    # getInfo/getRouters 用：取用户全量信息（角色/部门），程序 join 拼接
    # 返回 camelCase Hash（含 roles 数组），排除停用/删除
    def find_one_user_all_by_id(user_id)
      user = SysUser.where(user_id: user_id, del_flag: '0', status: '0').first
      return nil if user.nil?

      role_rows = SysRole
                  .joins("JOIN sys_user_role ON sys_role.role_id = sys_user_role.role_id")
                  .where('sys_user_role.user_id' => user_id, 'sys_role.del_flag' => '0', 'sys_role.status' => '0')
                  .select('sys_role.role_id', 'sys_role.role_key', 'sys_role.role_name', 'sys_role.data_scope')
      roles = role_rows.map { |r| { 'roleId' => r.role_id, 'roleKey' => r.role_key, 'roleName' => r.role_name, 'dataScope' => r.data_scope } }

      dept = nil
      unless user.dept_dept_id.nil?
        d = SysDept.where(dept_id: user.dept_dept_id, del_flag: '0', status: '0').first
        dept = { 'deptId' => d.dept_id, 'deptName' => d.dept_name } if d
      end

      {
        'userId' => user.user_id,
        'userName' => user.user_name,
        'nickName' => user.nick_name,
        'userType' => user.user_type,
        'email' => user.email,
        'phonenumber' => user.phonenumber,
        'sex' => user.sex,
        'avatar' => user.avatar,
        'status' => user.status,
        'loginIp' => user.login_ip,
        'remark' => user.remark,
        'tenantId' => user.tenant_id,
        'deptId' => user.dept_dept_id,
        'dept' => dept,
        'roles' => roles,
      }
    end

    # ========== 用户管理（CRUD / 授权 / 状态 / 密码） ==========

    SUPER_ADMIN_USER_ID = 1

    def conn = ActiveRecord::Base.connection

    # 分页查询用户列表（dept 过滤 + roleId 正/反选 + 数据权限 SQL）
    # 对齐 NestJS UserService.list；返回 [rows(camelCase Hash 含 dept), total]
    def list(user_name: nil, phonenumber: nil, status: nil, dept_id: nil,
             begin_time: nil, end_time: nil, role_id: nil, reverse: false,
             data_scope_sql: nil, offset: 0, limit: 0)
      q = SysUser.where('sys_user.del_flag' => '0')
      q = TenantContext.scope(q, column: 'sys_user.tenant_id')
      q = q.where('sys_user.user_name LIKE ?', "%#{user_name}%") if user_name && !user_name.empty?
      q = q.where('sys_user.phonenumber LIKE ?', "%#{phonenumber}%") if phonenumber && !phonenumber.empty?
      q = q.where('sys_user.status' => status) if status && !status.empty?
      q = apply_create_time_range(q, begin_time, end_time)

      if dept_id && dept_id.to_i.positive?
        # 指定部门：只取该部门及子部门（mpath）
        q = q.joins("INNER JOIN sys_dept ON sys_dept.dept_id = sys_user.dept_dept_id AND concat('.', sys_dept.mpath) LIKE '%.#{dept_id.to_i}.%'")
      else
        # 始终 LEFT JOIN 部门，供 dataScope 的 sys_dept.dept_id 引用
        q = q.joins("LEFT JOIN sys_dept ON sys_dept.dept_id = sys_user.dept_dept_id")
      end
      if role_id && !reverse
        q = q.joins("INNER JOIN sys_user_role ur ON ur.user_id = sys_user.user_id")
             .joins("INNER JOIN sys_role r ON r.role_id = ur.role_id AND r.role_id = #{role_id.to_i} AND r.del_flag = '0'")
      elsif role_id && reverse
        q = q.where("sys_user.user_id NOT IN (SELECT u3.user_id FROM sys_user u3 LEFT JOIN sys_user_role ur2 ON ur2.user_id = u3.user_id LEFT JOIN sys_role r2 ON r2.role_id = ur2.role_id WHERE r2.role_id = #{role_id.to_i})")
      end
      q = q.where(data_scope_sql) if data_scope_sql

      q = q.order('sys_user.create_time ASC')
      total = q.count('DISTINCT sys_user.user_id')
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.select('sys_user.*').distinct.map { |u| user_list_row(u) }
      [rows, total]
    end

    # 通过 id 查全量信息（dept/posts/roles），程序 join
    def user_all_info(user_id, data_scope_sql: nil)
      query = TenantContext.scope(SysUser.where(user_id: user_id, del_flag: '0'))
      if data_scope_sql
        query = query.joins('LEFT JOIN sys_dept ON sys_dept.dept_id = sys_user.dept_dept_id').where(data_scope_sql)
      end
      user = query.select('sys_user.*').first || raise(BizError.call('NOT_FOUND'))

      build_full_user(user)
    end

    # 用户名排重（按租户 + 未删除）
    def find_one_by_user_name_state(user_name)
      q = SysUser.where(user_name: user_name, del_flag: '0')
      q = TenantContext.scope(q)
      q.first
    end

    # 新增用户
    def add_user(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      role_ids = (attrs['roleIds'] || []).map(&:to_i)
      post_ids = (attrs['postIds'] || []).map(&:to_i)
      assert_no_super_admin_role(role_ids)
      dept = resolve_dept(attrs['deptId'])
      posts = resolve_posts(post_ids)
      roles = resolve_roles(role_ids)
      tenant_id = TenantContext.required_tenant_id
      validate_account_count(tenant_id, 1)
      now = Time.now.utc

      row = build_user_row(attrs)
      row[:dept_dept_id] = dept ? dept.dept_id : nil
      row[:tenant_id] = tenant_id
      row[:create_by] = row[:update_by] = user_name
      row[:create_time] = row[:update_time] = now
      if attrs['password'] && !attrs['password'].empty?
        row[:password] = AuthService.bcrypt_hash(attrs['password'])
        row[:salt] = ''
      end

      ActiveRecord::Base.transaction do
        user = SysUser.new(row)
        user.save!
        uid = user.user_id
        insert_user_pairs('sys_user_post', 'post_id', uid, posts.map(&:post_id))
        insert_user_pairs('sys_user_role', 'role_id', uid, roles.map(&:role_id))
      end
    end

    # 编辑用户
    def update_user(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      user_id = attrs['userId'].to_i
      assert_not_super_admin_user(user_id)
      exist = find_by_id_scoped(user_id)
      raise ApiException.new('用户不存在或不属于当前租户') if exist.nil?

      if attrs['userName'] && !attrs['userName'].empty?
        same = find_one_by_user_name_state(attrs['userName'])
        raise ApiException.new('该用户名已存在，请更换') if same && same.user_id.to_i != user_id
      end
      role_ids = (attrs['roleIds'] || []).map(&:to_i)
      post_ids = (attrs['postIds'] || []).map(&:to_i)
      assert_no_super_admin_role(role_ids)
      dept = resolve_dept(attrs['deptId'])
      posts = resolve_posts(post_ids)
      roles = resolve_roles(role_ids)

      row = build_user_row(attrs)
      row[:dept_dept_id] = dept ? dept.dept_id : nil
      row[:tenant_id] = exist.tenant_id
      row[:update_by] = user_name
      row[:update_time] = Time.now.utc

      ActiveRecord::Base.transaction do
        SysUser.where(user_id: user_id).update_all(row)
        RawSql.delete('DELETE FROM sys_user_post WHERE user_id = ?', [user_id])
        RawSql.delete('DELETE FROM sys_user_role WHERE user_id = ?', [user_id])
        insert_user_pairs('sys_user_post', 'post_id', user_id, posts.map(&:post_id))
        insert_user_pairs('sys_user_role', 'role_id', user_id, roles.map(&:role_id))
      end
      bump_version(user_id)
    end

    # 软删除用户（IN 一条 SQL）
    def delete(user_id_arr, user_name)
      ids = user_id_arr.map(&:to_i)
      raise ApiException.new('超级管理员账号不允许删除') if ids.include?(SUPER_ADMIN_USER_ID)

      TenantContext.scope(SysUser.where(user_id: ids))
                   .update_all(del_flag: '2', update_by: user_name, update_time: Time.now.utc)
    end

    def find_by_id_scoped(user_id)
      TenantContext.scope(SysUser.where(user_id: user_id)).first
    end

    # 重置密码
    def reset_pwd(user_id, password, update_by)
      assert_not_super_admin_user(user_id)
      user = find_by_id_scoped(user_id)
      raise ApiException.new('用户不存在或不属于当前租户') if user.nil?

      SysUser.where(user_id: user_id).update_all(
        password: AuthService.bcrypt_hash(password), salt: '', update_by: update_by, update_time: Time.now.utc
      )
      bump_version(user_id)
    end

    # 改变用户状态
    def change_status(user_id, status, update_by)
      assert_not_super_admin_user(user_id)
      TenantContext.scope(SysUser.where(user_id: user_id))
                   .update_all(status: status, update_by: update_by, update_time: Time.now.utc)
    end

    # 更新个人信息（昵称/手机/邮箱/性别/头像）。对齐 NestJS updataProfile：仅按本人 userId 更新，不动角色岗位
    def update_profile(user_id, attrs)
      attrs = attrs.transform_keys(&:to_s)
      row = {
        nick_name: attrs['nickName'], phonenumber: attrs['phonenumber'],
        email: attrs['email'], sex: attrs['sex'], avatar: attrs['avatar']
      }.reject { |_, v| v.nil? }
      return if row.empty?

      row[:update_time] = Time.now.utc
      SysUser.where(user_id: user_id).update_all(row)
    end

    # 更新本人密码：按可信 userId 校验旧密码，修改后撤销全部旧会话。
    def update_self_pwd(user_id, old_password, new_password)
      user = SysUser.where(user_id: user_id, del_flag: '0').first
      raise ApiException.new('用户不存在') if user.nil?
      raise ApiException.new('旧密码错误') unless AuthService.bcrypt_check(old_password, user.password)

      SysUser.where(user_id: user.user_id).update_all(
        password: AuthService.bcrypt_hash(new_password), salt: '', update_time: Time.now.utc
      )
      bump_version(user.user_id)
    end

    # 全部角色列表（下拉）
    def list_all_roles
      q = SysRole.where(del_flag: '0')
      q = TenantContext.scope(q)
      q.order(role_sort: :asc, create_time: :asc).map do |r|
        {
          'roleId' => r.role_id, 'roleName' => r.role_name, 'roleKey' => r.role_key,
          'roleSort' => r.role_sort, 'status' => r.status, 'createTime' => r.create_time,
          'createBy' => r.create_by, 'remark' => r.remark
        }
      end
    end

    # 查询用户被分配的角色 + 全部角色（含 flag）
    def auth_role(user_id)
      rows = list_all_roles
      user = user_all_info(user_id)
      assigned = user['roles'].map { |r| r['roleId'] }.to_set
      roles = rows.map { |r| r.merge('flag' => assigned.include?(r['roleId'])) }
      { 'roles' => roles, 'user' => user }
    end

    # 给用户分配角色（delete+insert）
    def update_auth_role(user_id, role_id_arr, update_by)
      assert_not_super_admin_user(user_id)
      ids = role_id_arr.map(&:to_i)
      assert_no_super_admin_role(ids)
      user = find_by_id_scoped(user_id)
      raise ApiException.new('用户不存在或不属于当前租户') if user.nil?

      roles = resolve_roles(ids)
      ActiveRecord::Base.transaction do
        SysUser.where(user_id: user_id).update_all(update_by: update_by, update_time: Time.now.utc)
        RawSql.delete('DELETE FROM sys_user_role WHERE user_id = ?', [user_id])
        insert_user_pairs('sys_user_role', 'role_id', user_id, roles.map(&:role_id))
      end
      SessionCache.clear(user_id)
    end

    private

    # 组装用户全量信息（dept/posts/roles 程序 join）
    def build_full_user(user)
      dept = nil
      unless user.dept_dept_id.nil?
        d = SysDept.where(dept_id: user.dept_dept_id, del_flag: '0').first
        dept = { 'deptId' => d.dept_id, 'deptName' => d.dept_name } if d
      end
      posts = SysPost.joins("JOIN sys_user_post up ON up.post_id = sys_post.post_id")
                     .where('up.user_id' => user.user_id)
                     .map { |p| { 'postId' => p.post_id, 'postName' => p.post_name, 'postCode' => p.post_code } }
      roles = SysRole.joins("JOIN sys_user_role ur ON ur.role_id = sys_role.role_id")
                     .where('ur.user_id' => user.user_id, 'sys_role.del_flag' => '0')
                     .map { |r| { 'roleId' => r.role_id, 'roleName' => r.role_name, 'roleKey' => r.role_key } }
      user_list_row(user).merge('dept' => dept, 'posts' => posts, 'roles' => roles)
    end

    def user_list_row(u)
      {
        'userId' => u.user_id, 'userName' => u.user_name, 'nickName' => u.nick_name,
        'userType' => u.user_type, 'email' => u.email, 'phonenumber' => u.phonenumber,
        'sex' => u.sex, 'avatar' => u.avatar, 'status' => u.status, 'loginIp' => u.login_ip,
        'loginDate' => u.login_date, 'remark' => u.remark, 'createTime' => u.create_time,
        'createBy' => u.create_by, 'tenantId' => u.tenant_id, 'deptId' => u.dept_dept_id,
        'allowMultiSession' => u.allow_multi_session
      }
    end

    def apply_create_time_range(q, begin_time, end_time)
      q = q.where('sys_user.create_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('sys_user.create_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      q
    end

    # 解析部门：传了必须属于本租户
    def resolve_dept(dept_id)
      return nil if dept_id.nil? || dept_id.to_i <= 0

      dept = DeptService.find_by_id(dept_id)
      raise ApiException.new('部门不存在或不属于当前租户') if dept.nil?

      dept
    end

    # 解析岗位：数量必须与入参一致
    def resolve_posts(post_ids)
      return [] if post_ids.empty?

      posts = SysPost.where(post_id: post_ids)
      posts = TenantContext.scope(posts)
      arr = posts.to_a
      raise ApiException.new('存在不属于当前租户的岗位，操作被拒绝') if arr.length != post_ids.length

      arr
    end

    # 解析角色：数量必须与入参一致
    def resolve_roles(role_ids)
      return [] if role_ids.empty?

      roles = RoleService.list_by_id_arr(role_ids)
      raise ApiException.new('存在不属于当前租户的角色，操作被拒绝') if roles.length != role_ids.length

      roles
    end

    # 校验租户账号数上限
    def validate_account_count(tenant_id, add_count)
      return unless TenantContext.enabled?
      return if tenant_id.to_i.zero?

      tenant = SysTenant.where(tenant_id: tenant_id, del_flag: '0').first
      return if tenant.nil? || tenant.account_count.to_i <= 0

      current = SysUser.where(tenant_id: tenant_id, del_flag: '0').count
      if current + add_count > tenant.account_count
        raise ApiException.new("当前租户账号数已达上限（#{tenant.account_count}），无法新增")
      end
    end

    def assert_not_super_admin_user(user_id)
      raise ApiException.new('超级管理员账号受保护，不允许该操作') if user_id.to_i == SUPER_ADMIN_USER_ID
    end

    def assert_no_super_admin_role(role_id_arr)
      return if role_id_arr.nil? || role_id_arr.empty?

      admin = TenantContext.run_ignore { SysRole.where(role_id: role_id_arr, role_key: 'admin').first }
      raise ApiException.new('超级管理员角色不允许通过该接口分配') if admin
    end

    # 每次改密复用统一失效逻辑，连续修改也撤销所有旧会话。
    def bump_version(user_id)
      SessionCache.clear(user_id)
    end

    # 批量插入用户关联表（固定 user_id + 列字面量；值占位符防注入）
    def insert_user_pairs(table, col_b, user_id, other_ids)
      return if other_ids.nil? || other_ids.empty?

      values = other_ids.map { '(?, ?)' }.join(',')
      params = other_ids.flat_map { |id| [user_id, id] }
      RawSql.insert("INSERT INTO #{table} (user_id, #{col_b}) VALUES #{values}", params)
    end

    # 组装用户写入列（白名单）
    def build_user_row(attrs)
      {
        user_name: attrs['userName'], nick_name: attrs['nickName'], user_type: attrs['userType'],
        email: attrs['email'], phonenumber: attrs['phonenumber'], sex: attrs['sex'],
        avatar: attrs['avatar'], status: attrs['status'], remark: attrs['remark'],
        allow_multi_session: attrs['allowMultiSession']
      }.reject { |_, v| v.nil? }
    end
  end
end
