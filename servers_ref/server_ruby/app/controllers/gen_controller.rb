# 代码生成控制器（薄壳）。端点/权限串逐字对齐 NestJS GenController
# 路由顺序：静态段（db/list、preview、genCode、synchDb、batchGenCode、importTable）须在 catch-all :tableId 前注册
class GenController < ApplicationController
  before_action :authenticate!

  # GET tool/gen/list —— 已导入的生成表分页
  def list
    require_permissions!('tool:gen:list')
    offset, limit = pagination
    rows, total = GenService.list(table_name: params[:tableName], table_comment: params[:tableComment], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET tool/gen/db/list —— 数据库待导入表分页
  def db_list
    require_permissions!('tool:gen:list')
    offset, limit = pagination
    rows, total = GenService.list_db_tables(table_name: params[:tableName], table_comment: params[:tableComment], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # GET tool/gen/preview/:tableId —— 预览生成代码 { 路径 => 源码 }
  def preview
    require_permissions!('tool:gen:preview')
    render_data(GenService.preview(params[:tableId]))
  end

  # GET tool/gen/genCode/:tableName —— 生成代码到磁盘
  def gen_code
    require_permissions!('tool:gen:code')
    render_data(GenService.gen_code(params[:tableName]))
  end

  # GET tool/gen/synchDb/:tableName —— 同步数据库结构
  def synch_db
    require_permissions!('tool:gen:edit')
    GenService.synch_db(params[:tableName])
    render_ok
  end

  # GET tool/gen/batchGenCode?tables=a,b —— 批量生成 zip 下载
  def batch_gen_code
    require_permissions!('tool:gen:code')
    buffer = GenService.batch_gen_code(params[:tables].to_s.split(',').reject(&:empty?))
    send_data buffer, type: 'application/zip', filename: 'qadmin.zip', disposition: 'attachment'
  end

  # GET tool/gen/:tableId —— 表 + 字段详情（editTable 用）
  def show
    require_permissions!('tool:gen:query')
    table = GenService.get_info(params[:tableId])
    render_data({ 'info' => table, 'rows' => table['columns'] || [], 'tables' => [] })
  end

  # POST tool/gen/importTable?tables=a,b —— 导入表
  def import_table
    require_permissions!('tool:gen:import')
    GenService.import_tables(params[:tables].to_s.split(',').reject(&:empty?))
    render_ok
  end

  # PUT tool/gen —— 修改生成配置
  def update
    require_permissions!('tool:gen:edit')
    GenService.update(gen_params)
    render_ok
  end

  # DELETE tool/gen/:tableIds —— 删除生成配置（逗号分隔）
  def destroy
    require_permissions!('tool:gen:remove')
    GenService.delete(params[:tableIds].to_s.split(','))
    render_ok
  end

  private

  # 表配置 + 列配置（columns 数组放行嵌套键）
  def gen_params
    params.permit(
      :tableId, :tableComment, :className, :functionName, :functionAuthor, :remark,
      :genType, :genPath, :moduleName, :businessName, :packageName, :parentMenuId,
      :tplCategory, :treeCode, :treeName, :treeParentCode, :subTableName, :subTableFkName,
      columns: %i[columnId columnComment javaType javaField isInsert isEdit isList isQuery isRequired queryType htmlType dictType sort]
    ).to_h
  end
end
