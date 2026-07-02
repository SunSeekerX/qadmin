# 数据库浏览控制器（薄壳）。端点逐字对齐 NestJS MonDatabaseController
# 数据库行浏览=全库读(含凭据表)，锁超管角色 admin（聚合资源指标仍走 monitor:resource:list）
class DatabaseController < ApplicationController
  before_action :authenticate!
  before_action -> { require_roles!('admin') }

  # GET monitor/database/tables —— 所有表信息
  def tables
    render_data(DatabaseService.get_tables)
  end

  # GET monitor/database/columns/:tableName —— 表列信息
  def columns
    render_data(DatabaseService.get_columns(params[:tableName]))
  end

  # GET monitor/database/indexes/:tableName —— 表索引
  def indexes
    render_data(DatabaseService.get_indexes(params[:tableName]))
  end

  # GET monitor/database/data/:tableName —— 表数据（分页）
  def data
    offset, limit = pagination
    render_data(DatabaseService.get_table_data(
      params[:tableName],
      filter_column: params[:filterColumn], filter_value: params[:filterValue], filter_mode: params[:filterMode],
      order_by_column: params[:orderByColumn], is_asc: params[:isAsc],
      take: limit.positive? ? limit : nil, skip: offset
    ))
  end

  # GET monitor/database/create-sql/:tableName —— 建表语句
  def create_sql
    render_data(DatabaseService.get_create_sql(params[:tableName]))
  end
end
