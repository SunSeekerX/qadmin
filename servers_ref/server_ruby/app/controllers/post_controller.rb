# 岗位管理控制器（薄壳）。端点/权限串逐字对齐 NestJS PostController
class PostController < ApplicationController
  before_action :authenticate!

  # POST system/post —— 新增（岗位编码查重）
  def create
    require_permissions!('system:post:add')
    validate! do |v|
      v.object_body!
      v.required(:postCode); v.string(:postCode); v.length(:postCode, max: 64)
      v.required(:postName); v.string(:postName); v.length(:postName, max: 50); v.matches(:postName, /\A(?!.*<script)/i)
      v.required(:postSort); v.number(:postSort)
      v.required(:status); v.string(:status)
    end
    if PostService.find_by_post_code(params[:postCode])
      raise ApiException.new('岗位编码已存在，请更换')
    end
    PostService.add_or_update(post_params, current_user_name)
    render_ok
  end

  # GET system/post/list —— 分页查询
  def list
    require_permissions!('system:post:query')
    offset, limit = pagination
    rows, total = PostService.list(
      post_code: params[:postCode], post_name: params[:postName], status: params[:status],
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET system/post/:postId —— 岗位详情
  def show
    require_permissions!('system:post:query')
    render_data(PostService.find_by_id(params[:postId]))
  end

  # PUT system/post —— 编辑
  def update
    require_permissions!('system:post:edit')
    validate! do |v|
      v.object_body!
      v.string(:postCode); v.length(:postCode, max: 64)
      v.string(:postName); v.length(:postName, max: 50); v.matches(:postName, /\A(?!.*<script)/i)
      v.number(:postSort)
      v.string(:status)
    end
    PostService.add_or_update(post_params, current_user_name)
    render_ok
  end

  # DELETE system/post/:postIds —— 删除（逗号分隔）
  def destroy
    require_permissions!('system:post:remove')
    PostService.delete(params[:postIds].to_s.split(','))
    render_ok
  end

  private

  def post_params
    params.permit(:postId, :postCode, :postName, :postSort, :status, :remark).to_h
  end
end
