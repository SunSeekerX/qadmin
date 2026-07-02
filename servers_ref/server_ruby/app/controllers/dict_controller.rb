# 字典管理控制器（薄壳）。端点/权限串逐字对齐 NestJS DictController
# 挂在 system 下；dict/data/type/:dictType 等渲染端点仅需登录（前端 useDict 全站通用）
class DictController < ApplicationController
  before_action :authenticate!

  # ========== 字典类型 ==========

  # POST system/dict/type —— 新增字典类型
  def add_type
    require_permissions!('system:dict:add')
    validate! do |v|
      v.object_body!
      v.required(:dictName); v.string(:dictName)
      v.required(:dictType); v.string(:dictType); v.length(:dictType, max: 100)
      v.required(:status); v.string(:status)
    end
    DictService.add_or_update_type(type_params, current_user_name)
    render_ok
  end

  # GET system/dict/type/list —— 字典类型分页
  def type_list
    require_permissions!('system:dict:query')
    offset, limit = pagination
    rows, total = DictService.type_list(
      dict_name: params[:dictName], dict_type: params[:dictType], status: params[:status],
      begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # DELETE system/dict/type/refreshCache —— 刷新缓存
  def refresh_cache
    require_permissions!('system:dict:remove')
    DictService.refresh_cache
    render_ok
  end

  # GET system/dict/type/optionselect —— 全部字典类型（下拉）
  def option_select
    require_permissions!('system:dict:query')
    rows, = DictService.type_list
    render_data(rows)
  end

  # GET system/dict/type/:typeId —— 字典类型详情
  def one_type
    require_permissions!('system:dict:query')
    render_data(DictService.find_dict_type_by_id(params[:typeId]))
  end

  # PUT system/dict/type —— 编辑字典类型
  def update_type
    require_permissions!('system:dict:edit')
    validate! do |v|
      v.object_body!
      v.string(:dictName)
      v.string(:dictType); v.length(:dictType, max: 100)
      v.string(:status)
    end
    DictService.add_or_update_type(type_params, current_user_name)
    render_ok
  end

  # DELETE system/dict/type/:typeIds —— 删除字典类型（逗号分隔）
  def delete_type
    require_permissions!('system:dict:remove')
    DictService.delete_by_dict_id_arr(params[:typeIds].to_s.split(','))
    render_ok
  end

  # ========== 字典数据 ==========

  # GET system/dict/data/type/:dictType —— 按字典类型查数据（仅登录，无细粒度权限）
  def data_by_type
    render_data(DictService.get_dict_data_by_dict_type(params[:dictType]))
  end

  # GET system/dict/data/list —— 字典数据分页
  def data_list
    require_permissions!('system:dict:query')
    validate! { |v| v.required(:dictType); v.string(:dictType) }
    offset, limit = pagination
    rows, total = DictService.dict_data_list(
      dict_type: params[:dictType].to_s, status: params[:status], dict_label: params[:dictLabel],
      offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # POST system/dict/data —— 新增字典数据
  def add_data
    require_permissions!('system:dict:add')
    validate! do |v|
      v.object_body!
      v.required(:dictSort); v.number(:dictSort)
      v.required(:dictLabel); v.string(:dictLabel)
      v.required(:dictValue); v.string(:dictValue)
      v.required(:status); v.string(:status)
      v.required(:dictType); v.string(:dictType)
    end
    DictService.add_or_update_dict_data(data_params, current_user_name)
    render_ok
  end

  # GET system/dict/data/:dictCode —— 字典数据详情
  def one_data
    require_permissions!('system:dict:query')
    render_data(DictService.find_dict_data_by_id(params[:dictCode]))
  end

  # PUT system/dict/data —— 编辑字典数据
  def update_data
    require_permissions!('system:dict:edit')
    DictService.add_or_update_dict_data(data_params, current_user_name)
    render_ok
  end

  # DELETE system/dict/data/:dictDatas —— 删除字典数据（逗号分隔）
  def delete_data
    require_permissions!('system:dict:remove')
    DictService.delete_dict_data_by_ids(params[:dictDatas].to_s.split(','))
    render_ok
  end

  private

  def type_params
    params.permit(:dictId, :dictName, :dictType, :status, :remark).to_h
  end

  def data_params
    params.permit(:dictCode, :dictSort, :dictLabel, :dictValue, :cssClass, :listClass, :isDefault, :status, :dictType, :remark).to_h
  end
end
