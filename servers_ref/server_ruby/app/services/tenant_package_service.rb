require 'json'

# 租户套餐服务（CRUD）。逐字对齐 NestJS TenantPackageService
# 不隔离租户（平台级资源）；menu_ids JSON 数组；软删 del_flag
# 套餐菜单变更时级联更新该套餐下所有租户的角色权限（回调注入 on_menu_change）
class TenantPackageService
  class << self
    # 新增套餐（套餐名查重）
    def add_package(attrs)
      attrs = attrs.transform_keys(&:to_s)
      valid_name_duplicate(attrs['name'])
      now = Time.now.utc
      SysTenantPackage.new(build_row(attrs).merge(create_time: now, update_time: now)).save!
    end

    # 编辑套餐，菜单变化时级联更新该套餐下所有租户的角色权限
    def update_package(attrs, on_menu_change: nil)
      attrs = attrs.transform_keys(&:to_s)
      package_id = attrs['packageId'].to_i
      old = find_by_id(package_id)
      raise ApiException.new('套餐不存在') if old.nil?

      valid_name_duplicate(attrs['name'], package_id)
      new_menu_ids = normalize_menu_ids(attrs['menuIds'])
      menu_changed = old_menu_ids(old).sort != new_menu_ids.sort
      SysTenantPackage.where(package_id: package_id).update_all(build_row(attrs).merge(update_time: Time.now.utc))
      on_menu_change.call(package_id, new_menu_ids) if menu_changed && on_menu_change
    end

    # 分页查询套餐：name 模糊、status 精确
    def list(name: nil, status: nil, offset: 0, limit: 0)
      q = SysTenantPackage.where(del_flag: '0')
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      q = q.where(status: status) if status && !status.empty?
      q = q.order(create_time: :asc)
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |p| package_row(p) }
      [rows, total]
    end

    # 启用套餐列表（新增/编辑租户时下拉用）
    def list_enabled
      SysTenantPackage.where(del_flag: '0', status: '0').order(create_time: :asc)
                      .map { |p| { 'packageId' => p.package_id, 'name' => p.name } }
    end

    def find_by_id(package_id)
      SysTenantPackage.where(package_id: package_id, del_flag: '0').first
    end

    # 校验套餐合法（存在/未停用），返回套餐
    def valid_package(package_id)
      pkg = find_by_id(package_id)
      raise ApiException.new('租户套餐不存在') if pkg.nil?
      raise ApiException.new("套餐【#{pkg.name}】已被停用") if pkg.status == '1'

      pkg
    end

    # 删除套餐：删前校验无租户在用，防悬空 package_id（count_in_use 回调注入）
    def delete(package_id_arr, update_by, count_in_use:)
      package_id_arr.each do |package_id|
        used = count_in_use.call(package_id)
        next unless used.positive?

        pkg = find_by_id(package_id)
        raise ApiException.new("套餐【#{pkg ? pkg.name : package_id}】仍被 #{used} 个租户使用，无法删除")
      end
      SysTenantPackage.where(package_id: package_id_arr)
                      .update_all(del_flag: '2', update_by: update_by, update_time: Time.now.utc)
    end

    # 取套餐 menu_ids（AR json 列已是 Array；兼容字符串）
    def menu_ids_of(pkg)
      old_menu_ids(pkg)
    end

    private

    def old_menu_ids(pkg)
      raw = pkg.menu_ids
      return raw.map(&:to_i) if raw.is_a?(Array)

      JSON.parse(raw.to_s).map(&:to_i)
    rescue JSON::ParserError => e
      warn e.full_message
      []
    end

    def normalize_menu_ids(menu_ids)
      Array(menu_ids).map(&:to_i)
    end

    def package_row(p)
      {
        'packageId' => p.package_id, 'name' => p.name, 'status' => p.status,
        'menuIds' => old_menu_ids(p), 'createTime' => p.create_time, 'updateTime' => p.update_time,
        'createBy' => p.create_by, 'updateBy' => p.update_by, 'remark' => p.remark
      }
    end

    def build_row(attrs)
      {
        name: attrs['name'], status: attrs['status'] || '0',
        menu_ids: normalize_menu_ids(attrs['menuIds']), remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end

    def valid_name_duplicate(name, exclude_id = nil)
      exist = SysTenantPackage.where(name: name, del_flag: '0').first
      raise ApiException.new('套餐名已存在，请更换') if exist && exist.package_id != exclude_id
    end
  end
end
