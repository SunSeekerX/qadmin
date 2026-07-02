require 'json'

# 租户服务：登录链路 validTenant + 平台管理端 CRUD。逐字对齐 NestJS TenantService
# 不隔离租户（平台级资源，控制器层 PlatformAdminGuard 限制仅系统租户 0 可操作）
# 软删 del_flag；建租户时在租户上下文内建管理员角色 + 用户；套餐菜单变更级联更新角色权限
class TenantService
  PACKAGE_ID_SYSTEM = 0

  class << self
    def conn = ActiveRecord::Base.connection

    # 校验租户合法（存在/未停用/未过期），供登录复用
    def valid_tenant(tenant_id, lang: I18nCatalog::DEFAULT_LANG)
      # 系统租户（平台超管）始终合法
      return if tenant_id == PACKAGE_ID_SYSTEM

      tenant = SysTenant.where(tenant_id: tenant_id, del_flag: '0').first
      raise BizError.call('TENANT_NOT_EXIST', lang: lang) if tenant.nil?
      raise BizError.call('TENANT_DISABLED', lang: lang, args: { name: tenant.name }) if tenant.status == '1'

      # DB 存 UTC，进程恒 UTC，直接按 UTC 比较过期时间
      if tenant.expire_time && tenant.expire_time.to_time < Time.now.utc
        raise BizError.call('TENANT_EXPIRED', lang: lang, args: { name: tenant.name })
      end
    end

    # 启用租户列表（登录页下拉，公开）
    def simple_list
      SysTenant.where(del_flag: '0', status: '0').order(create_time: :asc)
               .map { |t| { 'tenantId' => t.tenant_id, 'name' => t.name } }
    end

    # 按绑定域名查启用租户编号（登录页按域名自动定位，公开）
    def tenant_id_by_website(website)
      return nil if website.nil? || website.empty?

      t = SysTenant.where(website: website, del_flag: '0', status: '0').order(tenant_id: :asc).first
      t ? t.tenant_id : nil
    end

    # 按租户名查启用租户编号（公开）
    def tenant_id_by_name(name)
      return nil if name.nil? || name.empty?

      t = SysTenant.where(name: name, del_flag: '0', status: '0').first
      t ? t.tenant_id : nil
    end

    # 某租户套餐可用菜单编号；系统租户(0)返回 nil 表示不受套餐限制
    def tenant_allowed_menu_ids(tenant_id)
      return nil if tenant_id == 0

      tenant = SysTenant.where(tenant_id: tenant_id, del_flag: '0').first
      return [] if tenant.nil?

      pkg = TenantPackageService.find_by_id(tenant.package_id)
      pkg ? TenantPackageService.menu_ids_of(pkg) : []
    end

    # 租户自助注册：受系统配置开关与默认套餐控制，复用 create_tenant（公开）
    def register_tenant(attrs, lang: I18nCatalog::DEFAULT_LANG)
      attrs = attrs.transform_keys(&:to_s)
      enabled = ConfigService.lazy_find_by_config_key('tenant_register_enabled')
      raise ApiException.new('租户注册未开放') unless %w[true 1 Y].include?(enabled)

      # 防滥用：自助注册必须通过图形验证码，配合控制器层限流
      AuthService.check_img_captcha(attrs['uuid'], attrs['code'], lang: lang)
      package_id_str = ConfigService.lazy_find_by_config_key('tenant_register_package_id')
      package_id = package_id_str.to_i
      raise ApiException.new('租户注册套餐未配置') if package_id_str.empty? || package_id <= 0

      create_tenant({
        'name' => attrs['name'], 'contactName' => attrs['contactName'] || '', 'contactMobile' => attrs['contactMobile'] || '',
        'website' => nil, 'status' => '0', 'packageId' => package_id, 'expireTime' => nil, 'accountCount' => 0,
        'username' => attrs['username'], 'password' => attrs['password']
      }, 'register')
    end

    # 新增租户：建租户 → 在租户上下文内建管理员角色 + 管理员用户 → 回填 contactUserId
    def create_tenant(attrs, create_by)
      attrs = attrs.transform_keys(&:to_s)
      valid_name_duplicate(attrs['name'])
      valid_website_duplicate(attrs['website'])
      pkg = TenantPackageService.valid_package(attrs['packageId'])
      now = Time.now.utc

      tenant_id = nil
      begin
        tenant = SysTenant.new(
          name: attrs['name'], contact_name: attrs['contactName'], contact_mobile: attrs['contactMobile'],
          website: present_website(attrs['website']), status: attrs['status'] || '0',
          package_id: attrs['packageId'], expire_time: attrs['expireTime'], account_count: attrs['accountCount'],
          create_by: create_by, update_by: create_by, create_time: now, update_time: now
        )
        tenant.save!
        tenant_id = tenant.tenant_id
      rescue ActiveRecord::RecordNotUnique => e
        warn e.full_message
        raise ApiException.new('该域名已被其他租户绑定，请更换')
      end

      menu_ids = TenantPackageService.menu_ids_of(pkg)
      # 在新租户上下文内建管理员角色 + 用户（手动设 tenant_id，无 subscriber）
      TenantContext.run(tenant_id) do
        menus = MenuService.list_by_id_arr(menu_ids)
        role = SysRole.new(
          role_name: '租户管理员', role_key: 'tenant_admin', role_sort: 0, data_scope: '1',
          menu_check_strictly: 1, dept_check_strictly: 1, status: '0', del_flag: '0', remark: '系统自动生成',
          tenant_id: tenant_id, create_by: create_by, update_by: create_by, create_time: now, update_time: now
        )
        role.save!
        insert_pairs('sys_role_menu', 'role_id', 'menu_id', role.role_id, menus.map(&:menu_id))

        user = SysUser.new(
          user_name: attrs['username'], nick_name: attrs['username'],
          password: AuthService.bcrypt_hash(attrs['password']), salt: '', status: '0', del_flag: '0',
          tenant_id: tenant_id, create_by: create_by, update_by: create_by, create_time: now, update_time: now
        )
        user.save!
        RawSql.insert('INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)', [user.user_id, role.role_id])

        SysTenant.where(tenant_id: tenant_id).update_all(contact_user_id: user.user_id, update_time: Time.now.utc)
      end
      tenant_id
    end

    # 编辑租户；套餐变化时级联更新该租户角色权限
    def update_tenant(attrs, update_by)
      attrs = attrs.transform_keys(&:to_s)
      tenant_id = attrs['tenantId'].to_i
      old = SysTenant.where(tenant_id: tenant_id, del_flag: '0').first
      raise ApiException.new('租户不存在') if old.nil?
      raise ApiException.new('系统租户不允许修改') if old.package_id == PACKAGE_ID_SYSTEM

      valid_name_duplicate(attrs['name'], tenant_id)
      valid_website_duplicate(attrs['website'], tenant_id)
      pkg = TenantPackageService.valid_package(attrs['packageId'])
      begin
        SysTenant.where(tenant_id: tenant_id).update_all(
          name: attrs['name'], contact_name: attrs['contactName'], contact_mobile: attrs['contactMobile'],
          website: present_website(attrs['website']), status: attrs['status'], package_id: attrs['packageId'],
          expire_time: attrs['expireTime'], account_count: attrs['accountCount'],
          update_by: update_by, update_time: Time.now.utc
        )
      rescue ActiveRecord::RecordNotUnique => e
        warn e.full_message
        raise ApiException.new('该域名已被其他租户绑定，请更换')
      end
      update_tenant_role_menu(tenant_id, TenantPackageService.menu_ids_of(pkg)) if old.package_id != attrs['packageId'].to_i
    end

    # 删除租户（系统租户禁删，软删）
    def delete_tenant(tenant_id_arr, update_by)
      ids = tenant_id_arr.map(&:to_i)
      ids.each do |tenant_id|
        tenant = SysTenant.where(tenant_id: tenant_id, del_flag: '0').first
        raise ApiException.new('系统租户不允许删除') if tenant && tenant.package_id == PACKAGE_ID_SYSTEM
      end
      SysTenant.where(tenant_id: ids).update_all(del_flag: '2', update_by: update_by, update_time: Time.now.utc)
    end

    # 套餐菜单变更时级联更新某租户的角色权限：管理员角色替换为套餐菜单，其他角色取交集
    def update_tenant_role_menu(tenant_id, menu_ids)
      TenantContext.run(tenant_id) do
        valid_menu_ids = MenuService.list_by_id_arr(menu_ids).map(&:menu_id)
        allowed = valid_menu_ids.to_set
        roles = SysRole.where(tenant_id: tenant_id, del_flag: '0').to_a
        roles.each do |role|
          new_menu_ids = if role.role_key == 'tenant_admin'
                           valid_menu_ids
                         else
                           rows = RawSql.query('SELECT menu_id FROM sys_role_menu WHERE role_id = ?', [role.role_id])
                           rows.map { |r| r['menu_id'] }.select { |id| allowed.include?(id) }
                         end
          RawSql.delete('DELETE FROM sys_role_menu WHERE role_id = ?', [role.role_id])
          insert_pairs('sys_role_menu', 'role_id', 'menu_id', role.role_id, new_menu_ids)
          SysRole.where(role_id: role.role_id).update_all(update_time: Time.now.utc)
        end
      end
    end

    # 套餐菜单变更入口，供 package service 级联调用：更新所有用该套餐的租户
    def on_package_menu_change(package_id, menu_ids)
      SysTenant.where(package_id: package_id, del_flag: '0').each do |tenant|
        update_tenant_role_menu(tenant.tenant_id, menu_ids)
      end
    end

    # 统计仍在使用某套餐的租户数（删除套餐前校验，防悬空 package_id）
    def count_by_package_id(package_id)
      SysTenant.where(package_id: package_id, del_flag: '0').count
    end

    # 分页查询租户：name 模糊、status 精确
    def list(name: nil, status: nil, offset: 0, limit: 0)
      q = SysTenant.where(del_flag: '0')
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      q = q.where(status: status) if status && !status.empty?
      q = q.order(create_time: :asc)
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |t| tenant_row(t) }
      [rows, total]
    end

    def find_by_id(tenant_id)
      row = SysTenant.where(tenant_id: tenant_id, del_flag: '0').first
      row ? tenant_row(row) : nil
    end

    private

    # 空域名存 NULL（允许多租户不绑定），非空唯一
    def present_website(website)
      website && !website.to_s.empty? ? website : nil
    end

    # 批量插入关联表（列名固定字面量，值用占位符防注入）
    def insert_pairs(table, col_a, col_b, fixed_id, other_ids)
      return if other_ids.nil? || other_ids.empty?

      values = other_ids.map { '(?, ?)' }.join(',')
      params = other_ids.flat_map { |id| [fixed_id, id] }
      RawSql.insert("INSERT INTO #{table} (#{col_a}, #{col_b}) VALUES #{values}", params)
    end

    def valid_name_duplicate(name, exclude_id = nil)
      exist = SysTenant.where(name: name, del_flag: '0').first
      raise ApiException.new('租户名已存在，请更换') if exist && exist.tenant_id != exclude_id
    end

    # 校验绑定域名唯一（空域名不参与），防止域名定位路由到任意租户
    def valid_website_duplicate(website, exclude_id = nil)
      return if website.nil? || website.to_s.empty?

      exist = SysTenant.where(website: website, del_flag: '0').first
      raise ApiException.new('该域名已被其他租户绑定，请更换') if exist && exist.tenant_id != exclude_id
    end

    def tenant_row(t)
      {
        'tenantId' => t.tenant_id, 'name' => t.name, 'contactName' => t.contact_name,
        'contactMobile' => t.contact_mobile, 'website' => t.website, 'contactUserId' => t.contact_user_id,
        'status' => t.status, 'packageId' => t.package_id, 'expireTime' => t.expire_time,
        'accountCount' => t.account_count, 'createTime' => t.create_time, 'updateTime' => t.update_time,
        'createBy' => t.create_by, 'updateBy' => t.update_by, 'remark' => t.remark
      }
    end
  end
end
