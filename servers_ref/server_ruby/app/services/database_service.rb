require 'json'

# 数据库自省服务：INFORMATION_SCHEMA 只读查询（表/列/索引/数据/建表SQL）
# 逐行对齐 NestJS MonDatabaseService(mon_database.service.ts)。参数化防注入，表名/列名先校验存在再拼字面量
# 控制器锁超管角色（全库读含凭据表）
class DatabaseService
  LIMIT = 1000

  class << self
    def conn = ActiveRecord::Base.connection

    # 校验表名存在（防 SQL 注入），返回真实表名
    def validate_table_name(table_name)
      row = RawSql.query_one(
        'SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?',
        [table_name]
      )
      raise ApiException.new('表不存在') if row.nil?

      row['TABLE_NAME']
    end

    # 校验列名存在于指定表（防 SQL 注入），返回真实列名
    def validate_column_name(table_name, column_name)
      row = RawSql.query_one(
        'SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?',
        [table_name, column_name]
      )
      raise ApiException.new('列不存在') if row.nil?

      row['COLUMN_NAME']
    end

    # 所有表元信息
    def get_tables
      conn.exec_query(<<~SQL).to_a
        SELECT
          TABLE_NAME as tableName, AUTO_INCREMENT as autoIncrement, UPDATE_TIME as updateTime,
          DATA_LENGTH as dataLength, INDEX_LENGTH as indexLength, ENGINE as engine,
          TABLE_ROWS as tableRows, TABLE_COMMENT as tableComment, CREATE_TIME as createTime
        FROM information_schema.TABLES
        WHERE TABLE_SCHEMA = DATABASE()
        ORDER BY TABLE_NAME
      SQL
    end

    # 表列信息
    def get_columns(table_name)
      safe = validate_table_name(table_name)
      RawSql.query(<<~SQL, [safe])
        SELECT
          COLUMN_NAME as columnName, COLUMN_TYPE as columnType, IS_NULLABLE as isNullable,
          COLUMN_DEFAULT as columnDefault, COLUMN_COMMENT as columnComment, COLUMN_KEY as columnKey,
          EXTRA as extra, ORDINAL_POSITION as ordinalPosition
        FROM information_schema.COLUMNS
        WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?
        ORDER BY ORDINAL_POSITION
      SQL
    end

    # 表索引
    def get_indexes(table_name)
      safe = validate_table_name(table_name)
      conn.exec_query("SHOW INDEX FROM `#{safe}`").to_a
    end

    # 主键列名（支持复合主键，稳定排序兜底）
    def primary_key_columns(table_name)
      RawSql.query(
        "SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION",
        [table_name]
      ).map { |r| r['COLUMN_NAME'] }
    end

    # 表数据（分页+排序+过滤）
    def get_table_data(table_name, filter_column: nil, filter_value: nil, filter_mode: nil,
                       order_by_column: nil, is_asc: nil, take: nil, skip: nil)
      safe = validate_table_name(table_name)

      where_clause = ''
      binds = []
      if filter_column && !filter_column.to_s.empty? && filter_value && !filter_value.to_s.empty?
        safe_col = validate_column_name(safe, filter_column)
        if filter_mode == 'exact'
          where_clause = "WHERE `#{safe_col}` = ?"
          binds << filter_value
        else
          where_clause = "WHERE `#{safe_col}` LIKE ?"
          binds << "%#{filter_value}%"
        end
      end

      pk_cols = primary_key_columns(safe)
      order_clause = ''
      if order_by_column && !order_by_column.to_s.empty?
        safe_order = validate_column_name(safe, order_by_column)
        direction = is_asc == 'ascending' ? 'ASC' : 'DESC'
        pk_extra = pk_cols.reject { |c| c == safe_order }
        suffix = pk_extra.empty? ? '' : ', ' + pk_extra.map { |c| "`#{c}` #{direction}" }.join(', ')
        order_clause = "ORDER BY `#{safe_order}` #{direction}#{suffix}"
      elsif !pk_cols.empty?
        order_clause = "ORDER BY #{pk_cols.map { |c| "`#{c}` ASC" }.join(', ')}"
      end

      total = RawSql.query_one("SELECT COUNT(*) as total FROM `#{safe}` #{where_clause}", binds)['total'].to_i

      lim = (take || LIMIT).to_i
      off = (skip || 0).to_i
      # LIMIT/OFFSET 语法上必须裸整数（quote 会加引号致语法错），用 to_i 直接内联，非用户输入无注入风险
      rows = RawSql.query("SELECT * FROM `#{safe}` #{where_clause} #{order_clause} LIMIT #{lim} OFFSET #{off}", binds)

      columns =
        if rows.length.positive?
          rows.first.keys
        else
          RawSql.query(
            'SELECT COLUMN_NAME as columnName FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? ORDER BY ORDINAL_POSITION',
            [safe]
          ).map { |c| c['columnName'] }
        end

      { 'rows' => rows, 'total' => total, 'columns' => columns }
    end

    # 建表语句
    def get_create_sql(table_name)
      safe = validate_table_name(table_name)
      row = conn.exec_query("SHOW CREATE TABLE `#{safe}`").first
      { 'tableName' => safe, 'createSql' => row['Create Table'] }
    end
  end
end
