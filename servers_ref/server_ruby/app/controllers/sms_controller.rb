# 短信控制器（薄壳）。端点/权限串逐字对齐 NestJS SmsController
# Controller 'system/sms'：渠道/模板/日志 + 发测试短信
class SmsController < ApplicationController
  before_action :authenticate!

  # ========== 渠道 ==========

  # GET system/sms/channel/list —— 分页查询渠道
  def channel_list
    require_permissions!('system:sms-channel:query')
    offset, limit = pagination
    rows, total = SmsService.channel_list(signature: params[:signature], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/sms/channel/enabled-list —— 启用渠道列表（仅需登录）
  def channel_enabled_list
    render_data(SmsService.channel_enabled_list)
  end

  # GET system/sms/channel/:id —— 渠道详情
  def channel_detail
    require_permissions!('system:sms-channel:query')
    render_data(SmsService.find_channel_by_id(params[:id]))
  end

  # POST system/sms/channel —— 新增渠道
  def add_channel
    require_permissions!('system:sms-channel:add')
    validate! do |v|
      v.object_body!
      v.required(:code); v.string(:code)
    end
    SmsService.add_channel(channel_params)
    render_ok
  end

  # PUT system/sms/channel —— 编辑渠道
  def update_channel
    require_permissions!('system:sms-channel:edit')
    SmsService.update_channel(channel_params)
    render_ok
  end

  # DELETE system/sms/channel/:ids —— 删除渠道（逗号分隔）
  def delete_channel
    require_permissions!('system:sms-channel:remove')
    SmsService.delete_channel(params[:ids].to_s.split(','))
    render_ok
  end

  # ========== 模板 ==========

  # GET system/sms/template/list —— 分页查询模板
  def template_list
    require_permissions!('system:sms-template:query')
    offset, limit = pagination
    rows, total = SmsService.template_list(code: params[:code], status: params[:status], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/sms/template/:id —— 模板详情
  def template_detail
    require_permissions!('system:sms-template:query')
    render_data(SmsService.find_template_by_id(params[:id]))
  end

  # POST system/sms/template —— 新增模板
  def add_template
    require_permissions!('system:sms-template:add')
    validate! do |v|
      v.object_body!
      v.required(:code); v.string(:code)
      v.required(:content); v.string(:content)
      v.required(:channelId); v.number(:channelId)
    end
    SmsService.add_template(template_params)
    render_ok
  end

  # PUT system/sms/template —— 编辑模板
  def update_template
    require_permissions!('system:sms-template:edit')
    SmsService.update_template(template_params)
    render_ok
  end

  # DELETE system/sms/template/:ids —— 删除模板（逗号分隔）
  def delete_template
    require_permissions!('system:sms-template:remove')
    SmsService.delete_template(params[:ids].to_s.split(','))
    render_ok
  end

  # ========== 日志 / 发送 ==========

  # GET system/sms/log/list —— 分页查询发送日志
  def log_list
    require_permissions!('system:sms-log:query')
    offset, limit = pagination
    rows, total = SmsService.log_list(mobile: params[:mobile], send_status: params[:sendStatus], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # POST system/sms/send-test —— 发送测试短信
  def send_test
    require_permissions!('system:sms-template:edit')
    render_data(SmsService.send_sms(params[:mobile], params[:templateCode], params[:params]&.to_unsafe_h))
  end

  private

  def channel_params
    params.permit(:id, :signature, :code, :apiUrl, :apiKey, :apiSecret, :status, :remark).to_h
  end

  def template_params
    params.permit(:id, :code, :name, :content, :apiTemplateId, :channelId, :status, :remark).to_h
  end
end
