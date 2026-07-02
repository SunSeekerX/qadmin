require 'json'

# 短信服务：渠道/模板 CRUD + 发送（落日志）。逐行对齐 NestJS SmsService / PHP SmsService
# 表名无前缀：sms_channel / sms_template / sms_log（无 tenant_id）
# 渠道密钥 api_key/api_secret 明文落库（与 NestJS 一致），出参打码 ******，编辑回传打码值时保持原值
class SmsService
  class << self
    # ========== 发送 ==========

    # 按模板编码发短信，落发送日志，返回 {success,error?}
    def send_sms(mobile, template_code, params)
      template = SmsTemplate.where(code: template_code, status: '0').first
      raise ApiException.new('短信模板不存在或已停用') if template.nil?

      channel = SmsChannel.where(id: template.channel_id.to_i, status: '0').first
      raise ApiException.new('短信渠道不存在或已停用') if channel.nil?

      content = MailService.render(template.content, params)
      result =
        begin
          SmsSender.send(channel, mobile, content, template.api_template_id, params || {})
        rescue StandardError => e
          warn e.full_message
          { success: false, error: e.message.to_s }
        end
      SmsLog.new(
        channel_id: channel.id, template_id: template.id, template_code: template_code,
        mobile: mobile, content: content, params: params ? JSON.generate(params) : nil,
        send_status: result[:success] ? '1' : '2',
        error_msg: (result[:error] || '').to_s[0, 512],
        create_time: Time.now.utc
      ).save!
      result
    end

    # ========== 渠道 ==========

    def add_channel(dto)
      now = Time.now.utc
      SmsChannel.new(
        signature: dto['signature'], code: dto['code'], api_url: dto['apiUrl'].to_s,
        api_key: dto['apiKey'].to_s, api_secret: dto['apiSecret'].to_s, status: dto['status'], remark: dto['remark'].to_s,
        create_time: now, update_time: now
      ).save!
    end

    # 编辑渠道：api_key/api_secret 打码值保持原值
    def update_channel(dto)
      exist = SmsChannel.where(id: dto['id']).first
      raise ApiException.new('渠道不存在') if exist.nil?

      # 只更新 dto 显式带上的列（对齐 NestJS/TypeORM 只 set 提供字段），未带的列保持原值
      # 避免把 NOT NULL 列写成 nil。api_key/api_secret 打码值保持原值
      row = { update_time: Time.now.utc }
      row[:signature] = dto['signature'] if dto.key?('signature')
      row[:code] = dto['code'] if dto.key?('code')
      row[:api_url] = dto['apiUrl'] if dto.key?('apiUrl')
      row[:api_key] = dto['apiKey'] if dto.key?('apiKey') && !Sensitive.masked_or_empty?(dto['apiKey'])
      row[:api_secret] = dto['apiSecret'] if dto.key?('apiSecret') && !Sensitive.masked_or_empty?(dto['apiSecret'])
      row[:status] = dto['status'] if dto.key?('status')
      SmsChannel.where(id: dto['id']).update_all(row)
    end

    def delete_channel(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      SmsChannel.where(id: ids).delete_all unless ids.empty?
    end

    def channel_list(signature: nil, status: nil, offset: 0, limit: 0)
      q = SmsChannel.all
      q = q.where('signature LIKE ?', "%#{signature}%") if signature && !signature.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| channel_row(r) }, total]
    end

    def channel_enabled_list
      SmsChannel.where(status: '0').order(create_time: :asc).pluck(:id, :signature, :code)
                .map { |id, signature, code| { 'id' => id, 'signature' => signature, 'code' => code } }
    end

    def find_channel_by_id(id)
      row = SmsChannel.where(id: id).first
      row ? channel_row(row) : nil
    end

    # ========== 模板 ==========

    def add_template(dto)
      raise ApiException.new('模板编码已存在') if SmsTemplate.where(code: dto['code']).exists?

      now = Time.now.utc
      SmsTemplate.new(
        code: dto['code'], name: dto['name'], content: dto['content'],
        api_template_id: dto['apiTemplateId'].to_s, channel_id: dto['channelId'], status: dto['status'], remark: dto['remark'].to_s,
        create_time: now, update_time: now
      ).save!
    end

    def update_template(dto)
      exist = SmsTemplate.where(id: dto['id']).first
      raise ApiException.new('模板不存在') if exist.nil?

      SmsTemplate.where(id: dto['id']).update_all(
        code: dto['code'], name: dto['name'], content: dto['content'],
        api_template_id: dto['apiTemplateId'], channel_id: dto['channelId'], status: dto['status'],
        update_time: Time.now.utc
      )
    end

    def delete_template(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      SmsTemplate.where(id: ids).delete_all unless ids.empty?
    end

    def template_list(code: nil, status: nil, offset: 0, limit: 0)
      q = SmsTemplate.all
      q = q.where('code LIKE ?', "%#{code}%") if code && !code.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| template_row(r) }, total]
    end

    def find_template_by_id(id)
      row = SmsTemplate.where(id: id).first
      row ? template_row(row) : nil
    end

    # ========== 日志 ==========

    def log_list(mobile: nil, send_status: nil, offset: 0, limit: 0)
      q = SmsLog.all
      q = q.where('mobile LIKE ?', "%#{mobile}%") if mobile && !mobile.empty?
      q = q.where(send_status: send_status) if send_status && !send_status.empty?
      total = q.count
      q = q.order(id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| log_row(r) }, total]
    end

    private

    # 渠道行：apiKey/apiSecret 出参打码 ******
    def channel_row(r)
      {
        'id' => r.id, 'signature' => r.signature, 'code' => r.code, 'apiUrl' => r.api_url,
        'apiKey' => Sensitive.mask_password(r.api_key), 'apiSecret' => Sensitive.mask_password(r.api_secret),
        'status' => r.status, 'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def template_row(r)
      {
        'id' => r.id, 'code' => r.code, 'name' => r.name, 'content' => r.content,
        'apiTemplateId' => r.api_template_id, 'channelId' => r.channel_id, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def log_row(r)
      {
        'id' => r.id, 'channelId' => r.channel_id, 'templateId' => r.template_id,
        'templateCode' => r.template_code, 'mobile' => r.mobile, 'content' => r.content,
        'params' => r.params, 'sendStatus' => r.send_status, 'errorMsg' => r.error_msg,
        'createTime' => r.create_time
      }
    end
  end
end
