# 邮件服务：账号/模板 CRUD + 发送（落日志）。逐行对齐 NestJS MailService / PHP MailService
# 表名无前缀：mail_account / mail_template / mail_log（无 tenant_id，全局共享）
# 密钥 password 明文落库（与 NestJS 一致），出参打码 ******，编辑回传打码值时保持原值
class MailService
  class << self
    # ========== 发送 ==========

    # 按模板编码发邮件，落发送日志，返回 {success,error?}。模板/账号缺失或停用直接抛错（不落日志）
    def send(to, template_code, params)
      template = MailTemplate.where(code: template_code, status: '0').first
      raise ApiException.new('邮件模板不存在或已停用') if template.nil?

      account = MailAccount.where(id: template.account_id.to_i, status: '0').first
      raise ApiException.new('邮箱账号不存在或已停用') if account.nil?

      title = render(template.title, params)
      content = render(template.content, params)
      result = MailSender.send_mail(account, to, title, content, template.nickname.to_s)
      MailLog.new(
        account_id: account.id, template_id: template.id, template_code: template_code,
        to_mail: to, title: title, content: content,
        send_status: result[:success] ? '1' : '2',
        error_msg: (result[:error] || '').to_s[0, 512],
        create_time: Time.now.utc
      ).save!
      result
    end

    # 占位符替换：{key} -> String(params[key])；未知占位符保留 {key}
    def render(content, params)
      return content if params.nil?

      content.to_s.gsub(/\{(\w+)\}/) do
        key = Regexp.last_match(1)
        params.key?(key) ? stringify(params[key]) : "{#{key}}"
      end
    end

    # 对齐 NestJS String()：null->"null"、true/false->"true"/"false"
    def stringify(value)
      return 'null' if value.nil?
      return 'true' if value == true
      return 'false' if value == false

      value.to_s
    end

    # ========== 账号 ==========

    def add_account(dto)
      now = Time.now.utc
      MailAccount.new(
        name: dto['name'], mail: dto['mail'], username: dto['username'].to_s, password: dto['password'].to_s,
        host: dto['host'], port: dto['port'], ssl: dto['ssl'], status: dto['status'], remark: dto['remark'].to_s,
        create_time: now, update_time: now
      ).save!
    end

    # 编辑账号：仅写 dto 显式带上的列（对齐 NestJS/TypeORM 只 set 提供字段），未带列保持原值
    # 避免把 NOT NULL 列写成 nil；密码打码值保持原值
    def update_account(dto)
      exist = MailAccount.where(id: dto['id']).first
      raise ApiException.new('账号不存在') if exist.nil?

      row = { update_time: Time.now.utc }
      row[:name] = dto['name'] if dto.key?('name')
      row[:mail] = dto['mail'] if dto.key?('mail')
      row[:username] = dto['username'] if dto.key?('username')
      row[:password] = dto['password'] if dto.key?('password') && !Sensitive.masked_or_empty?(dto['password'])
      row[:host] = dto['host'] if dto.key?('host')
      row[:port] = dto['port'] if dto.key?('port')
      row[:ssl] = dto['ssl'] if dto.key?('ssl')
      row[:status] = dto['status'] if dto.key?('status')
      MailAccount.where(id: dto['id']).update_all(row)
    end

    def delete_account(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      MailAccount.where(id: ids).delete_all unless ids.empty?
    end

    # 账号分页：mail LIKE，status 仅 truthy 时过滤，ORDER BY create_time ASC
    def account_list(mail: nil, status: nil, offset: 0, limit: 0)
      q = MailAccount.all
      q = q.where('mail LIKE ?', "%#{mail}%") if mail && !mail.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| account_row(r) }, total]
    end

    # 启用账号下拉：仅 id/name/mail，status='0'
    def account_enabled_list
      MailAccount.where(status: '0').order(create_time: :asc).pluck(:id, :name, :mail)
                 .map { |id, name, mail| { 'id' => id, 'name' => name, 'mail' => mail } }
    end

    def find_account_by_id(id)
      row = MailAccount.where(id: id).first
      row ? account_row(row) : nil
    end

    # ========== 模板 ==========

    def add_template(dto)
      raise ApiException.new('模板编码已存在') if MailTemplate.where(code: dto['code']).exists?

      now = Time.now.utc
      MailTemplate.new(
        code: dto['code'], name: dto['name'], nickname: dto['nickname'].to_s, title: dto['title'].to_s,
        content: dto['content'], account_id: dto['accountId'], status: dto['status'], remark: dto['remark'].to_s,
        create_time: now, update_time: now
      ).save!
    end

    def update_template(dto)
      exist = MailTemplate.where(id: dto['id']).first
      raise ApiException.new('模板不存在') if exist.nil?

      MailTemplate.where(id: dto['id']).update_all(
        code: dto['code'], name: dto['name'], nickname: dto['nickname'], title: dto['title'],
        content: dto['content'], account_id: dto['accountId'], status: dto['status'],
        update_time: Time.now.utc
      )
    end

    def delete_template(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      MailTemplate.where(id: ids).delete_all unless ids.empty?
    end

    def template_list(code: nil, status: nil, offset: 0, limit: 0)
      q = MailTemplate.all
      q = q.where('code LIKE ?', "%#{code}%") if code && !code.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| template_row(r) }, total]
    end

    def find_template_by_id(id)
      row = MailTemplate.where(id: id).first
      row ? template_row(row) : nil
    end

    # ========== 日志 ==========

    # 日志分页：to_mail LIKE，send_status 仅 truthy 时过滤，ORDER BY id DESC
    def log_list(to_mail: nil, send_status: nil, offset: 0, limit: 0)
      q = MailLog.all
      q = q.where('to_mail LIKE ?', "%#{to_mail}%") if to_mail && !to_mail.empty?
      q = q.where(send_status: send_status) if send_status && !send_status.empty?
      total = q.count
      q = q.order(id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| log_row(r) }, total]
    end

    private

    # 账号行：全列 camelCase；password 出参打码 ******（对齐 @Sensitive(password)）
    def account_row(r)
      {
        'id' => r.id, 'name' => r.name, 'mail' => r.mail, 'username' => r.username,
        'password' => Sensitive.mask_password(r.password),
        'host' => r.host, 'port' => r.port, 'ssl' => r.ssl, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def template_row(r)
      {
        'id' => r.id, 'code' => r.code, 'name' => r.name, 'nickname' => r.nickname,
        'title' => r.title, 'content' => r.content, 'accountId' => r.account_id, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def log_row(r)
      {
        'id' => r.id, 'accountId' => r.account_id, 'templateId' => r.template_id,
        'templateCode' => r.template_code, 'toMail' => r.to_mail, 'title' => r.title,
        'content' => r.content, 'sendStatus' => r.send_status, 'errorMsg' => r.error_msg,
        'createTime' => r.create_time
      }
    end
  end
end
