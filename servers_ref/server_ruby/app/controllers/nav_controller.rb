# 导航控制器（薄壳）。端点/权限串逐字对齐 NestJS NavController（Controller 'nav'）
# nav/data 公开（无鉴权）；其余 GET 需登录；写操作需 biz:nav:* 权限
class NavController < ApplicationController
  before_action :authenticate!, except: [:data]

  # GET nav/data —— 前端展示的导航数据（公开）
  def data
    render_data(NavService.full_nav_data)
  end

  # ========== 分类 ==========

  # GET nav/categories —— 分页获取分类列表
  def categories
    offset, limit = pagination
    rows, total = NavService.categories_paging(offset: offset, limit: limit)
    render_data({ 'rows' => rows, 'total' => total })
  end

  # GET nav/categories/:id —— 分类详情
  def category_show
    render_data(NavService.category_by_id(params[:id].to_i))
  end

  # POST nav/categories —— 创建分类
  def category_create
    require_permissions!('biz:nav:add')
    validate! do |v|
      v.object_body!
      v.required(:name, allow_blank: false); v.string(:name); v.length(:name, min: 2, max: 50)
      v.number(:sort)
    end
    render_data(NavService.create_category(category_params, current_user_name))
  end

  # PUT nav/categories/:id —— 更新分类
  def category_update
    require_permissions!('biz:nav:edit')
    NavService.update_category(params[:id].to_i, category_params, current_user_name)
    render_data(NavService.category_by_id(params[:id].to_i))
  end

  # DELETE nav/categories/:id —— 删除分类
  def category_destroy
    require_permissions!('biz:nav:remove')
    render_data(NavService.delete_category(params[:id].to_i))
  end

  # DELETE nav/categories —— 批量删除分类（body 逗号分隔/数组）
  def category_bulk_destroy
    require_permissions!('biz:nav:remove')
    render_data(NavService.delete_categories(id_list))
  end

  # ========== 网站 ==========

  # GET nav/websites —— 获取网站列表
  def websites
    render_data(NavService.websites)
  end

  # GET nav/websites/:id —— 网站详情
  def website_show
    render_data(NavService.website_by_id(params[:id].to_i))
  end

  # GET nav/categories/:categoryId/websites —— 分类下的网站列表
  def websites_by_category
    render_data(NavService.websites_by_category(params[:categoryId].to_i))
  end

  # GET nav/categories/:categoryId/websites/paging —— 分页获取分类下的网站
  def websites_by_category_paging
    offset, limit = pagination
    rows, total = NavService.websites_by_category_paging(params[:categoryId].to_i, offset: offset, limit: limit)
    render_data({ 'rows' => rows, 'total' => total })
  end

  # POST nav/websites —— 创建网站
  def website_create
    require_permissions!('biz:nav:add')
    validate! do |v|
      v.object_body!
      v.required(:name, allow_blank: false); v.string(:name); v.length(:name, min: 2, max: 100)
      v.length(:description, min: 2, max: 200)
      v.required(:url, allow_blank: false); v.string(:url); v.url(:url)
      v.length(:color, min: 7, max: 7); v.matches(:color, /\A#[0-9A-Fa-f]{6}\z/)
      v.number(:sort)
      v.required(:categoryId); v.number(:categoryId)
    end
    render_data(NavService.create_website(website_params, current_user_name))
  end

  # PUT nav/websites/:id —— 更新网站
  def website_update
    require_permissions!('biz:nav:edit')
    NavService.update_website(params[:id].to_i, website_params, current_user_name)
    render_data(NavService.website_by_id(params[:id].to_i))
  end

  # DELETE nav/websites/:id —— 删除网站
  def website_destroy
    require_permissions!('biz:nav:remove')
    render_data(NavService.delete_website(params[:id].to_i))
  end

  # DELETE nav/websites —— 批量删除网站（body 逗号分隔/数组）
  def website_bulk_destroy
    require_permissions!('biz:nav:remove')
    render_data(NavService.delete_websites(id_list))
  end

  # PUT nav/:type/:id/sort —— 更新排序（type: categories|websites）
  def update_sort
    require_permissions!('biz:nav:edit')
    type = params[:type] == 'categories' ? 'category' : 'website'
    render_data(NavService.update_sort(type, params[:id].to_i, params[:sort].to_i))
  end

  # GET nav/check-url —— 检查 URL 是否有效
  def check_url
    render_data({ 'success' => NavService.check_url(params[:url].to_s) })
  end

  # GET nav/favicon —— 获取网站图标
  def favicon
    render_data(NavService.favicon(params[:url].to_s))
  end

  private

  def category_params
    params.permit(:name, :sort, :remark).to_h
  end

  def website_params
    params.permit(:name, :description, :url, :color, :sort, :categoryId, :remark).to_h
  end

  # 批量删除入参：NestJS 用 ParseArrayPipe 接 body（逗号分隔字符串或 JSON 数组）
  # Rails 把裸 JSON 数组解析进 params[:_json]；逗号分隔字符串退化从 ids 取
  def id_list
    raw = params[:_json] || params[:ids] || request.request_parameters[:ids]
    return raw if raw.is_a?(Array)

    raw.to_s.split(',')
  end
end
