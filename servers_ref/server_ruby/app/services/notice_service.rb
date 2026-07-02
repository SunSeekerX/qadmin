# 通知公告服务（CRUD）。逐字对齐 NestJS NoticeService。租户隔离按 TenantContext 过滤
class NoticeService
  class << self
    # 新增或编辑
    def add_or_update(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      notice_id = attrs['noticeId']
      is_update = notice_id && notice_id.to_i.positive?
      now = Time.now.utc
      row = build_row(attrs)
      if is_update
        exist = find_by_id(notice_id)
        raise ApiException.new('公告不存在或不属于当前租户') if exist.nil?

        # tenant_id 不在 build_row 里，update_all 不动该列，原租户归属保持不变（无需回填）
        row[:update_by] = user_name
        row[:update_time] = now
        SysNotice.where(notice_id: notice_id).update_all(row)
      else
        row[:tenant_id] = TenantContext.required_tenant_id
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
        SysNotice.new(row).save!
      end
    end

    # 分页查询：noticeTitle/createBy 模糊、noticeType 精确
    def list(notice_title: nil, create_by: nil, notice_type: nil, offset: 0, limit: 0)
      q = TenantContext.scope(SysNotice.all)
      q = q.where('notice_title LIKE ?', "%#{notice_title}%") if notice_title && !notice_title.empty?
      q = q.where('create_by LIKE ?', "%#{create_by}%") if create_by && !create_by.empty?
      q = q.where(notice_type: notice_type) if notice_type && !notice_type.empty?
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      # 列表不返回 notice_content（对齐 NestJS select）
      rows = q.map { |n| list_row(n) }
      [rows, total]
    end

    def find_by_id(notice_id)
      row = TenantContext.scope(SysNotice.where(notice_id: notice_id)).first
      row ? detail_row(row) : nil
    end

    # 删除（按租户过滤，防跨租户删）
    def delete(notice_id_arr)
      ids = notice_id_arr.map(&:to_i)
      TenantContext.scope(SysNotice.where(notice_id: ids)).delete_all unless ids.empty?
    end

    private

    def list_row(n)
      {
        'noticeId' => n.notice_id, 'noticeTitle' => n.notice_title, 'createBy' => n.create_by,
        'createTime' => n.create_time, 'noticeType' => n.notice_type, 'status' => n.status
      }
    end

    def detail_row(n)
      {
        'noticeId' => n.notice_id, 'noticeTitle' => n.notice_title, 'noticeType' => n.notice_type,
        'noticeContent' => n.notice_content, 'status' => n.status,
        'createTime' => n.create_time, 'updateTime' => n.update_time,
        'createBy' => n.create_by, 'updateBy' => n.update_by, 'remark' => n.remark
      }
    end

    def build_row(attrs)
      {
        notice_title: attrs['noticeTitle'], notice_type: attrs['noticeType'],
        notice_content: attrs['noticeContent'], status: attrs['status'], remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end
  end
end
