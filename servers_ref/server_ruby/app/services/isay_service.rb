# 随言服务：语录 CRUD + 公开列表（无鉴权）+ 状态过滤
# 逐行对齐 NestJS IsayService(isay.service.ts)。全局表无 tenant_id
class IsayService
  class << self
    def add(dto, user_name)
      now = Time.now.utc
      BizIsay.new(
        content: dto['content'], status: dto['status'],
        create_by: user_name, update_by: user_name, create_time: now, update_time: now
      ).save!
    end

    def update(dto, user_name)
      BizIsay.where(id: dto['id'].to_i).update_all(
        content: dto['content'], status: dto['status'], update_by: user_name, update_time: Time.now.utc
      )
    end

    # 管理端列表：status 精确、keyword 模糊匹配 content，ORDER BY create_time DESC
    def list(status: nil, keyword: nil, offset: 0, limit: 0)
      q = BizIsay.all
      q = q.where(status: status) if status && !status.empty?
      q = q.where('content LIKE ?', "%#{keyword}%") if keyword && !keyword.empty?
      total = q.count
      q = q.order(create_time: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| isay_row(r) }, total]
    end

    # 公开列表：仅 status='0'（发布），只返回 id/content/createTime
    def public_list(keyword: nil, offset: 0, limit: 0)
      q = BizIsay.where(status: '0')
      q = q.where('content LIKE ?', "%#{keyword}%") if keyword && !keyword.empty?
      total = q.count
      q = q.order(create_time: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |r| { 'id' => r.id, 'content' => r.content, 'createTime' => r.create_time } }
      [rows, total]
    end

    def find_by_id(id)
      row = BizIsay.where(id: id).first
      row ? isay_row(row) : nil
    end

    def delete(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      BizIsay.where(id: ids).delete_all unless ids.empty?
    end

    private

    def isay_row(r)
      {
        'id' => r.id, 'content' => r.content, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end
  end
end
