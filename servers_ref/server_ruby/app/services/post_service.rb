# 岗位管理服务（CRUD + 用户管理下拉）。逐字对齐 NestJS PostService
# 租户隔离：按 TenantContext 过滤；关联表 sys_user_post 由 user service 程序读写
class PostService
  class << self
    # 全部岗位（按租户），用户新增/编辑下拉
    def list_all
      q = TenantContext.scope(SysPost.all)
      q.order(post_sort: :asc, create_time: :asc).map { |p| post_row(p) }
    end

    # 通过岗位编码查询（按租户）
    def find_by_post_code(post_code)
      TenantContext.scope(SysPost.where(post_code: post_code)).first
    end

    # 新增或编辑
    def add_or_update(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      post_id = attrs['postId']
      is_update = post_id && post_id.to_i.positive?
      now = Time.now.utc
      row = build_row(attrs)
      if is_update
        exist = find_by_id(post_id)
        raise ApiException.new('岗位不存在或不属于当前租户') if exist.nil?

        row[:tenant_id] = exist.tenant_id
        row[:update_by] = user_name
        row[:update_time] = now
        SysPost.where(post_id: post_id).update_all(row)
      else
        row[:tenant_id] = TenantContext.required_tenant_id
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
        SysPost.new(row).save!
      end
    end

    # 分页查询：postCode/postName 模糊、status 精确
    def list(post_code: nil, post_name: nil, status: nil, offset: 0, limit: 0)
      q = TenantContext.scope(SysPost.all)
      q = q.where('post_code LIKE ?', "%#{post_code}%") if post_code && !post_code.empty?
      q = q.where('post_name LIKE ?', "%#{post_name}%") if post_name && !post_name.empty?
      q = q.where(status: status) if status && !status.empty?
      q = q.order(post_sort: :asc, create_time: :asc)
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |p| post_row(p) }
      [rows, total]
    end

    def find_by_id(post_id)
      TenantContext.scope(SysPost.where(post_id: post_id)).first
    end

    # 通过 id 数组删除（按租户过滤，防跨租户删）
    def delete(post_id_arr)
      ids = post_id_arr.map(&:to_i)
      TenantContext.scope(SysPost.where(post_id: ids)).delete_all unless ids.empty?
    end

    # 通过 id 数组查询所有符合的数据（按租户）
    def list_by_id_arr(id_arr)
      return [] if id_arr.nil? || id_arr.empty?

      TenantContext.scope(SysPost.where(post_id: id_arr)).to_a
    end

    private

    def post_row(p)
      {
        'postId' => p.post_id, 'postCode' => p.post_code, 'postName' => p.post_name,
        'postSort' => p.post_sort, 'status' => p.status,
        'createTime' => p.create_time, 'createBy' => p.create_by, 'remark' => p.remark
      }
    end

    def build_row(attrs)
      {
        post_code: attrs['postCode'], post_name: attrs['postName'],
        post_sort: attrs['postSort'], status: attrs['status'], remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end
  end
end
