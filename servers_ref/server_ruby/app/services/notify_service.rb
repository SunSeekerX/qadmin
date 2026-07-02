# 站内信服务：模板 CRUD + 我的消息（列表/已读/未读数/删除）。逐行对齐 NestJS NotifyService
# 表名无前缀：notify_template / notify_message（无 tenant_id，notify_message 按 user_id 隔离）
# 注：Ruby 端无 websocket，故 send 仅落库，不做 appEvents 实时推送
class NotifyService
  class << self
    # ========== 发送（供其他业务调用） ==========

    # 按模板编码向单个用户发站内信
    def send(code, user_id, params)
      template = NotifyTemplate.where(code: code, status: '0').first
      raise ApiException.new("通知模板[#{code}]不存在或已停用") if template.nil?

      now = Time.now.utc
      NotifyMessage.new(
        user_id: user_id, template_id: template.id, template_code: code,
        template_nickname: template.nickname, template_content: MailService.render(template.content, params),
        template_type: template.type, read_status: '0',
        create_time: now, update_time: now
      ).save!
    end

    # 批量向多个用户发同一模板（批量 INSERT 单条 SQL）
    def send_batch(code, user_id_arr, params)
      template = NotifyTemplate.where(code: code, status: '0').first
      raise ApiException.new("通知模板[#{code}]不存在或已停用") if template.nil?

      content = MailService.render(template.content, params)
      now = Time.now.utc
      rows = user_id_arr.map do |user_id|
        {
          user_id: user_id, template_id: template.id, template_code: code,
          template_nickname: template.nickname, template_content: content,
          template_type: template.type, read_status: '0', create_time: now, update_time: now
        }
      end
      NotifyMessage.insert_all(rows) unless rows.empty?
    end

    # ========== 我的消息 ==========

    def my_list(user_id, read_status: nil, offset: 0, limit: 0)
      q = NotifyMessage.where(user_id: user_id)
      q = q.where(read_status: read_status) if read_status && !read_status.empty?
      total = q.count
      q = q.order(id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| message_row(r) }, total]
    end

    def unread_count(user_id)
      NotifyMessage.where(user_id: user_id, read_status: '0').count
    end

    # 标记已读（仅本人未读消息）
    def mark_read(user_id, id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      return if ids.empty?

      now = Time.now.utc
      NotifyMessage.where(id: ids, user_id: user_id, read_status: '0')
                   .update_all(read_status: '1', read_time: now, update_time: now)
    end

    # 全部已读
    def mark_all_read(user_id)
      now = Time.now.utc
      NotifyMessage.where(user_id: user_id, read_status: '0')
                   .update_all(read_status: '1', read_time: now, update_time: now)
    end

    # 删除本人消息
    def delete_message(user_id, id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      NotifyMessage.where(id: ids, user_id: user_id).delete_all unless ids.empty?
    end

    # ========== 模板管理 ==========

    def add_template(dto)
      raise ApiException.new('模板编码已存在') if NotifyTemplate.where(code: dto['code']).exists?

      now = Time.now.utc
      NotifyTemplate.new(
        name: dto['name'], code: dto['code'], nickname: dto['nickname'].to_s,
        content: dto['content'], type: dto['type'], status: dto['status'], remark: dto['remark'].to_s,
        create_time: now, update_time: now
      ).save!
    end

    def update_template(dto)
      exist = NotifyTemplate.where(id: dto['id']).first
      raise ApiException.new('模板不存在') if exist.nil?

      # 只更新 dto 显式带上的列，未带列保持原值，避免把 NOT NULL 列写成 nil
      row = { update_time: Time.now.utc }
      %w[name code nickname content type status remark].each do |f|
        row[f.to_sym] = dto[f] if dto.key?(f)
      end
      NotifyTemplate.where(id: dto['id']).update_all(row)
    end

    def delete_template(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      NotifyTemplate.where(id: ids).delete_all unless ids.empty?
    end

    def template_list(name: nil, code: nil, status: nil, offset: 0, limit: 0)
      q = NotifyTemplate.all
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      q = q.where('code LIKE ?', "%#{code}%") if code && !code.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| template_row(r) }, total]
    end

    def find_template_by_id(id)
      row = NotifyTemplate.where(id: id).first
      row ? template_row(row) : nil
    end

    private

    def message_row(r)
      {
        'id' => r.id, 'userId' => r.user_id, 'templateId' => r.template_id, 'templateCode' => r.template_code,
        'templateNickname' => r.template_nickname, 'templateContent' => r.template_content,
        'templateType' => r.template_type, 'readStatus' => r.read_status, 'readTime' => r.read_time,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def template_row(r)
      {
        'id' => r.id, 'name' => r.name, 'code' => r.code, 'nickname' => r.nickname,
        'content' => r.content, 'type' => r.type, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end
  end
end
