require 'json'
require 'net/http'
require 'uri'
require 'cgi'

# ClickHouse 监控服务（弱依赖）：HTTP 接口查询表/列/数据/建表SQL + dashboard 概览
# 逐字对齐契约：CH 不可用 → 概览降级 connected:false、其它端点抛 503，不阻塞启动、不参与业务决策
# 复杂 schema-diff / schema-snapshot / execute-ddl 本端记 knownGap（仅 NestJS 完整实现）
class ClickhouseService
  LIMIT = 500
  READ_TIMEOUT = 8 # CH 仅分析(可丢)，故障/过载快速失败降级，不被拖垮

  class << self
    def empty_overview
      { 'connected' => false, 'version' => '', 'database' => '', 'uptime' => '',
        'tableCount' => 0, 'totalRows' => 0, 'totalBytes' => 0, 'topTables' => [] }
    end

    # ========== Dashboard 概览（弱依赖，失败返回 connected:false）==========

    def get_overview
      meta = query('SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db')
      parts = query(<<~SQL)
        SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes
        FROM system.parts WHERE database = currentDatabase() AND active = 1
        GROUP BY table ORDER BY bytes DESC
      SQL
      total_rows = parts.sum { |p| p['rows'].to_i }
      total_bytes = parts.sum { |p| p['bytes'].to_i }
      uptime_seconds = meta.first&.dig('uptime').to_i
      days = uptime_seconds / 86_400
      hours = (uptime_seconds % 86_400) / 3600
      minutes = (uptime_seconds % 3600) / 60
      {
        'connected' => true,
        'version' => meta.first&.dig('version') || '',
        'database' => meta.first&.dig('db') || '',
        'uptime' => "#{days}天#{hours}小时#{minutes}分钟",
        'tableCount' => parts.length, 'totalRows' => total_rows, 'totalBytes' => total_bytes,
        'topTables' => parts.first(5).map { |p| { 'tableName' => p['tableName'], 'rows' => p['rows'].to_i, 'bytes' => p['bytes'].to_i } }
      }
    rescue StandardError => e
      warn e.full_message
      empty_overview
    end

    # ========== 表概览 ==========

    def get_tables
      tables = query(<<~SQL)
        SELECT name AS tableName, engine, total_rows AS totalRows, total_bytes AS totalBytes,
          partition_key AS partitionKey, sorting_key AS sortingKey, primary_key AS primaryKey,
          metadata_modification_time AS metadataModificationTime
        FROM system.tables
        WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
        ORDER BY name
      SQL
      parts = query(<<~SQL)
        SELECT table AS tableName, count() AS partitionCount, sum(rows) AS activeRows,
          sum(bytes_on_disk) AS diskBytes, min(min_date) AS minDate, max(max_date) AS maxDate
        FROM system.parts WHERE database = currentDatabase() AND active = 1
        GROUP BY table ORDER BY table
      SQL
      parts_map = parts.each_with_object({}) { |p, h| h[p['tableName']] = p }
      tables.map do |t|
        p = parts_map[t['tableName']]
        {
          'tableName' => t['tableName'], 'engine' => t['engine'],
          'totalRows' => t['totalRows'].to_i, 'totalBytes' => t['totalBytes'].to_i,
          'partitionKey' => t['partitionKey'], 'sortingKey' => t['sortingKey'], 'primaryKey' => t['primaryKey'],
          'metadataModificationTime' => t['metadataModificationTime'],
          'partitionCount' => p ? p['partitionCount'].to_i : 0,
          'activeRows' => p ? p['activeRows'].to_i : 0,
          'diskBytes' => p ? p['diskBytes'].to_i : 0,
          'minDate' => p ? p['minDate'] : '', 'maxDate' => p ? p['maxDate'] : ''
        }
      end
    end

    # ========== 列信息 ==========

    def get_columns(table_name)
      safe = validate_table_name(table_name)
      query(<<~SQL, t: safe)
        SELECT name AS columnName, type AS columnType, default_kind AS defaultKind,
          default_expression AS defaultExpression, comment,
          is_in_sorting_key AS isInSortingKey, is_in_primary_key AS isInPrimaryKey,
          is_in_partition_key AS isInPartitionKey
        FROM system.columns WHERE database = currentDatabase() AND table = {t:String}
        ORDER BY position
      SQL
    end

    # ========== 数据浏览 ==========

    def get_table_data(table_name, filter_column: nil, filter_value: nil, filter_mode: nil,
                       order_by_column: nil, is_asc: nil, take: nil, skip: nil)
      safe = validate_table_name(table_name)
      table_info = query(
        'SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}',
        t: safe
      ).first

      where_clause = ''
      params = { t: safe }
      if filter_column && !filter_column.to_s.empty? && filter_value && !filter_value.to_s.empty?
        safe_col = validate_column_name(safe, filter_column)
        if filter_mode == 'exact'
          where_clause = "WHERE `#{safe_col}` = {filterVal:String}"
          params[:filterVal] = filter_value
        else
          where_clause = "WHERE toString(`#{safe_col}`) LIKE {filterVal:String}"
          params[:filterVal] = "%#{filter_value}%"
        end
      end

      order_clause = ''
      if order_by_column && !order_by_column.to_s.empty?
        safe_order = validate_column_name(safe, order_by_column)
        direction = is_asc == 'ascending' ? 'ASC' : 'DESC'
        order_clause = "ORDER BY `#{safe_order}` #{direction}"
      elsif table_info && !table_info['sortingKey'].to_s.empty?
        order_clause = "ORDER BY #{table_info['sortingKey']}"
      end

      lim = take || LIMIT
      off = skip || 0
      count_rows = query("SELECT count() AS total FROM `#{safe}` #{where_clause}", **params)
      rows = query("SELECT * FROM `#{safe}` #{where_clause} #{order_clause} LIMIT {lim:UInt32} OFFSET {off:UInt32}",
                   **params.merge(lim: lim, off: off))
      total = count_rows.first&.dig('total').to_i
      columns =
        if rows.length.positive?
          rows.first.keys
        else
          query('SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position', t: safe)
            .map { |c| c['columnName'] }
        end
      { 'rows' => rows, 'total' => total, 'columns' => columns }
    end

    # ========== 建表语句 ==========

    def get_create_sql(table_name)
      safe = validate_table_name(table_name)
      rows = query("SHOW CREATE TABLE `#{safe}`")
      { 'tableName' => safe, 'createSql' => rows.first&.values&.first || '' }
    end

    # ========== DDL 文件 ==========

    def get_ddl_content
      { 'content' => read_ddl_file, 'database' => Env.clickhouse_database }
    end

    # ========== Schema 快照 ==========
    # 当前库实际 schema（表 + 引擎/分区/排序键 + 列 + TTL + 建表语句）。对齐 NestJS getSchemaSnapshot
    def get_schema_snapshot
      tables = query(<<~SQL)
        SELECT name AS tableName, engine, engine_full AS engineFull,
          partition_key AS partitionKey, sorting_key AS sortingKey,
          primary_key AS primaryKey, sampling_key AS samplingKey,
          create_table_query AS createTableQuery
        FROM system.tables
        WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
        ORDER BY name
      SQL
      all_columns = query(<<~SQL)
        SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
        FROM system.columns WHERE database = currentDatabase()
        ORDER BY table, position
      SQL
      columns_by_table = all_columns.group_by { |c| c['tableName'] }

      {
        'database' => Env.clickhouse_database,
        'tables' => tables.map do |t|
          ttl_match = t['createTableQuery'].to_s.match(/TTL\s+(.+?)(?:\s+SETTINGS|\s*$)/i)
          {
            'tableName' => t['tableName'], 'engine' => t['engine'], 'engineFull' => t['engineFull'],
            'partitionKey' => t['partitionKey'], 'sortingKey' => t['sortingKey'],
            'primaryKey' => t['primaryKey'], 'samplingKey' => t['samplingKey'],
            'ttlExpression' => ttl_match ? ttl_match[1].strip : '',
            'columns' => (columns_by_table[t['tableName']] || []).map do |c|
              { 'name' => c['name'], 'type' => c['type'], 'defaultKind' => c['defaultKind'], 'defaultExpression' => c['defaultExpression'] }
            end,
            'createTableSql' => t['createTableQuery']
          }
        end
      }
    end

    private

    def validate_table_name(table_name)
      rows = query('SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}', name: table_name)
      raise ApiException.new('表不存在') if rows.empty?

      rows.first['name']
    end

    def validate_column_name(table_name, column_name)
      rows = query('SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}',
                   t: table_name, n: column_name)
      raise ApiException.new('列不存在') if rows.empty?

      rows.first['name']
    end

    def read_ddl_file
      path = File.join(Env.clickhouse_ddl_dir, 'clickhouse_ddl.sql')
      # DDL 用 __DB__ 占位模板，按当前库名替换
      File.read(path).gsub('__DB__', Env.clickhouse_database)
    rescue StandardError => e
      warn e.full_message
      raise ApiException.new('clickhouse_ddl.sql 文件不存在')
    end

    # CH HTTP 查询：SQL 走请求体，参数走 query string param_<name>（CH 原生防注入），FORMAT JSON
    # URL 为空或请求失败抛 503（弱依赖），调用方决定降级或上抛
    def query(sql, **params)
      raise ApiException.new('ClickHouse 暂不可用', 503) if Env.clickhouse_url.to_s.empty?

      uri = URI.parse(Env.clickhouse_url)
      qs = { 'database' => Env.clickhouse_database, 'default_format' => 'JSON' }
      params.each { |k, v| qs["param_#{k}"] = v.to_s }
      uri.query = URI.encode_www_form(qs)

      http = Net::HTTP.new(uri.host, uri.port)
      http.use_ssl = uri.scheme == 'https'
      http.read_timeout = READ_TIMEOUT
      http.open_timeout = READ_TIMEOUT
      req = Net::HTTP::Post.new(uri.request_uri)
      req['X-ClickHouse-User'] = Env.clickhouse_user
      req['X-ClickHouse-Key'] = Env.clickhouse_password unless Env.clickhouse_password.empty?
      req.body = sql
      res = http.request(req)
      raise ApiException.new("ClickHouse 查询失败: #{res.code}", 503) unless res.is_a?(Net::HTTPSuccess)

      body = res.body.to_s.strip
      return [] if body.empty?

      JSON.parse(body)['data'] || []
    rescue ApiException
      raise
    rescue StandardError => e
      warn e.full_message
      raise ApiException.new('ClickHouse 暂不可用', 503)
    end
  end
end
