# 随言控制器（薄壳）。端点/权限串逐字对齐 NestJS IsayController（Controller 'isay'）
# isay/public 公开（无鉴权）；其余需登录 + biz:isay:* 权限
class IsayController < ApplicationController
  before_action :authenticate!, except: [:public_list]

  # POST isay —— 新增随言
  def create
    require_permissions!('biz:isay:add')
    validate! do |v|
      v.object_body!
      v.required(:content); v.string(:content)
    end
    IsayService.add(isay_params, current_user_name)
    render_ok
  end

  # GET isay/public —— 公开列表（仅发布，无鉴权）
  def public_list
    offset, limit = pagination
    rows, total = IsayService.public_list(keyword: params[:keyword], offset: offset, limit: limit)
    render_data({ 'rows' => rows, 'total' => total })
  end

  # GET isay/list —— 管理端分页列表
  def list
    require_permissions!('biz:isay:query')
    offset, limit = pagination
    rows, total = IsayService.list(status: params[:status], keyword: params[:keyword], offset: offset, limit: limit)
    render_data({ 'rows' => rows, 'total' => total })
  end

  # GET isay/:id —— 随言详情
  def show
    require_permissions!('biz:isay:query')
    render_data(IsayService.find_by_id(params[:id].to_i))
  end

  # PUT isay —— 编辑随言
  def update
    require_permissions!('biz:isay:edit')
    IsayService.update(isay_params, current_user_name)
    render_ok
  end

  # DELETE isay/:ids —— 删除随言（逗号分隔）
  def destroy
    require_permissions!('biz:isay:remove')
    IsayService.delete(params[:ids].to_s.split(','))
    render_ok
  end

  private

  def isay_params
    params.permit(:id, :content, :status, :remark).to_h
  end
end
