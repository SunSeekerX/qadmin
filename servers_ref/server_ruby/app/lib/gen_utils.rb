# 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）
# 逐字对齐 NestJS tool/gen/gen_utils.ts
module GenUtils
  module_function

  # 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
  BASE_COLUMNS = %w[create_time update_time create_by update_by remark version del_flag tenant_id].freeze

  # 导入表名时尝试剥离的前缀
  STRIP_PREFIXES = %w[sys_ biz_ infra_ gen_ t_].freeze

  def base_column?(column_name) = BASE_COLUMNS.include?(column_name)

  def strip_table_prefix(table_name)
    STRIP_PREFIXES.each { |prefix| return table_name[prefix.length..] if table_name.start_with?(prefix) }
    table_name
  end

  # snake_case → camelCase
  def to_camel_case(str) = str.to_s.gsub(/_([a-z0-9])/) { Regexp.last_match(1).upcase }

  # snake_case → PascalCase
  def to_pascal_case(str)
    camel = to_camel_case(str)
    camel.empty? ? camel : camel[0].upcase + camel[1..]
  end

  # MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
  def mysql_to_java_type(column_type)
    type = column_type.to_s.downcase
    return 'Long' if type.start_with?('bigint')
    return 'Integer' if %w[int tinyint smallint mediumint].any? { |p| type.start_with?(p) }
    return 'BigDecimal' if type.start_with?('decimal', 'numeric')
    return 'Double' if type.start_with?('float', 'double')
    return 'Boolean' if type.start_with?('bit', 'bool')
    return 'Date' if type.start_with?('date', 'time', 'timestamp', 'year')

    'String'
  end

  # Java 类型 → TypeScript 类型
  def java_to_ts_type(java_type)
    return 'number' if %w[Long Integer Double BigDecimal].include?(java_type)
    return 'boolean' if java_type == 'Boolean'
    return 'Date' if java_type == 'Date'

    'string'
  end

  # Java 类型 → Ruby 注释用类型（生成 Ruby 模板时的字段类型说明）
  def java_to_ruby_type(java_type)
    return 'Integer' if %w[Long Integer].include?(java_type)
    return 'Float' if %w[Double BigDecimal].include?(java_type)
    return 'Boolean' if java_type == 'Boolean'
    return 'Time' if java_type == 'Date'

    'String'
  end

  # 解析 varchar(64) → 64
  def parse_column_length(column_type)
    m = column_type.to_s.match(/\((\d+)\)/)
    m ? m[1].to_i : nil
  end

  # 按列名 + Java 类型推断前端展示控件类型
  def infer_html_type(column_name, java_type, is_text)
    name = column_name.to_s.downcase
    return 'imageUpload' if name.match?(/(image|avatar|photo|cover|icon)/)
    return 'fileUpload' if name.match?(/(file|attachment)/)
    return 'textarea' if is_text || name.match?(/(content|detail|description|remark|intro)/)
    return 'datetime' if java_type == 'Date'
    return 'select' if name.match?(/(type|status|sex|gender|state|level|flag)$/) || name.start_with?('is_')

    'input'
  end

  # 是否文本大字段
  def text_type?(column_type) = column_type.to_s.match?(/text|json|blob/i)
end
