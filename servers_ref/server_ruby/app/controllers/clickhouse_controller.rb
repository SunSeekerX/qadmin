# ClickHouse 管理控制器（薄壳）。端点/权限串逐字对齐 NestJS MonClickHouseController
# 弱依赖：CH 不可用时 service 抛 503 降级。schema-diff/execute-ddl 为复杂 DDL 解析 + 漂移比对，
# 本端仅实现基础查询（tables/columns/data/create-sql/ddl-content/schema-snapshot），diff/execute-ddl 记 knownGap
class ClickhouseController < ApplicationController
  before_action :authenticate!

  # GET monitor/clickhouse/tables
  def tables
    require_permissions!('monitor:clickhouse:list')
    render_data(ClickhouseService.get_tables)
  end

  # GET monitor/clickhouse/columns/:tableName
  def columns
    require_permissions!('monitor:clickhouse:list')
    render_data(ClickhouseService.get_columns(params[:tableName]))
  end

  # GET monitor/clickhouse/data/:tableName
  def data
    require_permissions!('monitor:clickhouse:list')
    offset, limit = pagination
    render_data(ClickhouseService.get_table_data(
      params[:tableName],
      filter_column: params[:filterColumn], filter_value: params[:filterValue], filter_mode: params[:filterMode],
      order_by_column: params[:orderByColumn], is_asc: params[:isAsc],
      take: limit.positive? ? limit : nil, skip: offset
    ))
  end

  # GET monitor/clickhouse/create-sql/:tableName
  def create_sql
    require_permissions!('monitor:clickhouse:list')
    render_data(ClickhouseService.get_create_sql(params[:tableName]))
  end

  # GET monitor/clickhouse/ddl-content
  def ddl_content
    require_permissions!('monitor:clickhouse:list')
    render_data(ClickhouseService.get_ddl_content)
  end

  # GET monitor/clickhouse/schema-snapshot —— 当前库实际 schema 快照
  def schema_snapshot
    require_permissions!('monitor:clickhouse:list')
    render_data(ClickhouseService.get_schema_snapshot)
  end
end
