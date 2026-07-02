# 站内信控制器（薄壳）。端点/权限串逐字对齐 NestJS NotifyController
# Controller 'system/notify'：模板管理（需权限）+ 我的消息（仅需登录）
class NotifyController < ApplicationController
  before_action :authenticate!

  # ========== 模板管理 ==========

  # GET system/notify/template/list —— 分页查询模板
  def template_list
    require_permissions!('system:notify-template:query')
    offset, limit = pagination
    rows, total = NotifyService.template_list(
      name: params[:name], code: params[:code], status: params[:status], offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET system/notify/template/:id —— 模板详情
  def template_detail
    require_permissions!('system:notify-template:query')
    render_data(NotifyService.find_template_by_id(params[:id]))
  end

  # POST system/notify/template —— 新增模板
  def add_template
    require_permissions!('system:notify-template:add')
    validate! do |v|
      v.object_body!
      v.required(:name); v.string(:name)
      v.required(:code); v.string(:code)
      v.required(:content); v.string(:content)
    end
    NotifyService.add_template(template_params)
    render_ok
  end

  # PUT system/notify/template —— 编辑模板
  def update_template
    require_permissions!('system:notify-template:edit')
    NotifyService.update_template(template_params)
    render_ok
  end

  # DELETE system/notify/template/:ids —— 删除模板（逗号分隔）
  def delete_template
    require_permissions!('system:notify-template:remove')
    NotifyService.delete_template(params[:ids].to_s.split(','))
    render_ok
  end

  # POST system/notify/send-test —— 按模板发送站内信（测试）
  def send_test
    require_permissions!('system:notify-template:edit')
    NotifyService.send(params[:templateCode], params[:userId], params[:params]&.to_unsafe_h)
    render_ok
  end

  # ========== 我的消息（仅需登录） ==========

  # GET system/notify/message/my-list —— 我的站内信分页
  def my_list
    offset, limit = pagination
    rows, total = NotifyService.my_list(current_user_id, read_status: params[:readStatus], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET system/notify/message/unread-count —— 未读数量
  def unread_count
    render_data(NotifyService.unread_count(current_user_id))
  end

  # PUT system/notify/message/read —— 标记已读
  def read
    NotifyService.mark_read(current_user_id, Array(params[:ids]))
    render_ok
  end

  # PUT system/notify/message/read-all —— 全部已读
  def read_all
    NotifyService.mark_all_read(current_user_id)
    render_ok
  end

  # DELETE system/notify/message/:ids —— 删除我的消息（逗号分隔）
  def delete_message
    NotifyService.delete_message(current_user_id, params[:ids].to_s.split(','))
    render_ok
  end

  private

  def template_params
    params.permit(:id, :name, :code, :nickname, :content, :type, :status, :remark).to_h
  end
end
