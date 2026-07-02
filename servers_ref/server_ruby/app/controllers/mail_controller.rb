# 邮件控制器（薄壳）。端点/权限串逐字对齐 NestJS MailController
# Controller 'system/mail'：账号/模板/日志 + 发测试邮件
class MailController < ApplicationController
  before_action :authenticate!

  # ========== 账号 ==========

  # GET system/mail/account/list —— 分页查询账号
  def account_list
    require_permissions!('system:mail-account:query')
    offset, limit = pagination
    rows, total = MailService.account_list(mail: params[:mail], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/mail/account/enabled-list —— 启用账号列表（仅需登录）
  def account_enabled_list
    render_data(MailService.account_enabled_list)
  end

  # GET system/mail/account/:id —— 账号详情
  def account_detail
    require_permissions!('system:mail-account:query')
    render_data(MailService.find_account_by_id(params[:id]))
  end

  # POST system/mail/account —— 新增账号
  def add_account
    require_permissions!('system:mail-account:add')
    validate! do |v|
      v.object_body!
      v.required(:mail); v.string(:mail)
      v.required(:host); v.string(:host)
      v.required(:port); v.number(:port)
    end
    MailService.add_account(account_params)
    render_ok
  end

  # PUT system/mail/account —— 编辑账号
  def update_account
    require_permissions!('system:mail-account:edit')
    MailService.update_account(account_params)
    render_ok
  end

  # DELETE system/mail/account/:ids —— 删除账号（逗号分隔）
  def delete_account
    require_permissions!('system:mail-account:remove')
    MailService.delete_account(params[:ids].to_s.split(','))
    render_ok
  end

  # ========== 模板 ==========

  # GET system/mail/template/list —— 分页查询模板
  def template_list
    require_permissions!('system:mail-template:query')
    offset, limit = pagination
    rows, total = MailService.template_list(code: params[:code], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/mail/template/:id —— 模板详情
  def template_detail
    require_permissions!('system:mail-template:query')
    render_data(MailService.find_template_by_id(params[:id]))
  end

  # POST system/mail/template —— 新增模板
  def add_template
    require_permissions!('system:mail-template:add')
    validate! do |v|
      v.object_body!
      v.required(:code); v.string(:code)
      v.required(:title); v.string(:title)
      v.required(:content); v.string(:content)
      v.required(:accountId); v.number(:accountId)
    end
    MailService.add_template(template_params)
    render_ok
  end

  # PUT system/mail/template —— 编辑模板
  def update_template
    require_permissions!('system:mail-template:edit')
    MailService.update_template(template_params)
    render_ok
  end

  # DELETE system/mail/template/:ids —— 删除模板（逗号分隔）
  def delete_template
    require_permissions!('system:mail-template:remove')
    MailService.delete_template(params[:ids].to_s.split(','))
    render_ok
  end

  # ========== 日志 / 发送 ==========

  # GET system/mail/log/list —— 分页查询发送日志
  def log_list
    require_permissions!('system:mail-log:query')
    offset, limit = pagination
    rows, total = MailService.log_list(to_mail: params[:toMail], send_status: params[:sendStatus], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # POST system/mail/send-test —— 发送测试邮件
  def send_test
    require_permissions!('system:mail-template:edit')
    render_data(MailService.send(params[:to], params[:templateCode], params[:params]&.to_unsafe_h))
  end

  private

  def account_params
    params.permit(:id, :name, :mail, :username, :password, :host, :port, :ssl, :status, :remark).to_h
  end

  def template_params
    params.permit(:id, :code, :name, :nickname, :title, :content, :accountId, :status, :remark).to_h
  end
end
