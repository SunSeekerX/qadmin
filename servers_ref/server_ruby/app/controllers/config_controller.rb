# 参数设置控制器（薄壳）。端点/权限串逐字对齐 NestJS SysConfigController
# 路由前缀 system/config；refreshCache 与 configKey/:configKey 固定路径须先于 :configId
class ConfigController < ApplicationController
  before_action :authenticate!

  # POST system/config —— 新增
  def create
    require_permissions!('system:config:add')
    validate! do |v|
      v.object_body!
      v.required(:configName); v.string(:configName)
      v.required(:configKey); v.string(:configKey); v.length(:configKey, max: 100)
      v.required(:configValue); v.string(:configValue); v.length(:configValue, max: 500)
      v.required(:configType); v.string(:configType); v.in_set(:configType, %w[Y N])
    end
    ConfigService.add_or_update(config_params, current_user_name)
    render_ok
  end

  # GET system/config/list —— 分页查询
  def list
    require_permissions!('system:config:query')
    offset, limit = pagination
    rows, total = ConfigService.list(
      config_name: params[:configName], config_key: params[:configKey], config_type: params[:configType],
      begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # DELETE system/config/refreshCache —— 清除缓存
  def refresh_cache
    require_permissions!('system:config:remove')
    ConfigService.refresh_cache
    render_ok
  end

  # GET system/config/configKey/:configKey —— 通过键名查参数值（缓存查询）
  def one_by_config_key
    require_permissions!('system:config:query')
    render_data(ConfigService.lazy_find_by_config_key(params[:configKey]))
  end

  # GET system/config/:configId —— 通过 id 查参数
  def show
    require_permissions!('system:config:query')
    render_data(ConfigService.find_by_id(params[:configId]))
  end

  # PUT system/config —— 编辑
  def update
    require_permissions!('system:config:edit')
    validate! do |v|
      v.object_body!
      v.string(:configName)
      v.string(:configKey); v.length(:configKey, max: 100)
      v.string(:configValue); v.length(:configValue, max: 500)
      v.string(:configType); v.in_set(:configType, %w[Y N])
    end
    ConfigService.add_or_update(config_params, current_user_name)
    render_ok
  end

  # DELETE system/config/:configIds —— 删除（逗号分隔）
  def destroy
    require_permissions!('system:config:remove')
    ConfigService.delete(params[:configIds].to_s.split(','))
    render_ok
  end

  private

  def config_params
    params.permit(:configId, :configName, :configKey, :configValue, :configType, :remark).to_h
  end
end
