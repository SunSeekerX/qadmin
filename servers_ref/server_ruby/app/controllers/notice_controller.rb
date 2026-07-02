# 通知公告控制器（薄壳）。端点/权限串逐字对齐 NestJS NoticeController
class NoticeController < ApplicationController
  before_action :authenticate!

  # POST system/notice —— 新增
  def create
    require_permissions!('system:notice:add')
    validate! do |v|
      v.object_body!
      v.required(:noticeTitle); v.string(:noticeTitle); v.length(:noticeTitle, max: 50)
      v.required(:noticeType); v.string(:noticeType)
      v.required(:status); v.string(:status)
    end
    NoticeService.add_or_update(notice_params, current_user_name)
    render_ok
  end

  # GET system/notice/list —— 分页查询
  def list
    require_permissions!('system:notice:query')
    offset, limit = pagination
    rows, total = NoticeService.list(
      notice_title: params[:noticeTitle], create_by: params[:createBy], notice_type: params[:noticeType],
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET system/notice/:noticeId —— 公告详情
  def show
    require_permissions!('system:notice:query')
    render_data(NoticeService.find_by_id(params[:noticeId]))
  end

  # PUT system/notice —— 编辑
  def update
    require_permissions!('system:notice:edit')
    validate! do |v|
      v.object_body!
      v.string(:noticeTitle); v.length(:noticeTitle, max: 50)
      v.string(:noticeType)
      v.string(:status)
    end
    NoticeService.add_or_update(notice_params, current_user_name)
    render_ok
  end

  # DELETE system/notice/:noticeIds —— 删除（逗号分隔）
  def destroy
    require_permissions!('system:notice:remove')
    NoticeService.delete(params[:noticeIds].to_s.split(','))
    render_ok
  end

  private

  def notice_params
    params.permit(:noticeId, :noticeTitle, :noticeType, :noticeContent, :status, :remark).to_h
  end
end
