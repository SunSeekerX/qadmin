// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）

// 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
export const BASE_COLUMNS = new Set(['create_time', 'update_time', 'create_by', 'update_by', 'remark', 'version', 'del_flag', 'tenant_id'])

// 导入表名时尝试剥离的前缀
const STRIP_PREFIXES = ['sys_', 'biz_', 'infra_', 'gen_', 't_']

export const stripTablePrefix = (tableName: string): string => {
  for (const prefix of STRIP_PREFIXES) {
    if (tableName.startsWith(prefix)) return tableName.slice(prefix.length)
  }
  return tableName
}

// snake_case → camelCase
export const toCamelCase = (str: string): string => str.replace(/_([a-z0-9])/g, (_m, c) => c.toUpperCase())

// snake_case → PascalCase
export const toPascalCase = (str: string): string => {
  const camel = toCamelCase(str)
  return camel.charAt(0).toUpperCase() + camel.slice(1)
}

// MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
export const mysqlToJavaType = (columnType: string): string => {
  const type = columnType.toLowerCase()
  if (type.startsWith('bigint')) return 'Long'
  if (type.startsWith('int') || type.startsWith('tinyint') || type.startsWith('smallint') || type.startsWith('mediumint')) return 'Integer'
  if (type.startsWith('decimal') || type.startsWith('numeric')) return 'BigDecimal'
  if (type.startsWith('float') || type.startsWith('double')) return 'Double'
  if (type.startsWith('bit') || type.startsWith('bool')) return 'Boolean'
  if (type.startsWith('date') || type.startsWith('time') || type.startsWith('timestamp') || type.startsWith('year')) return 'Date'
  return 'String'
}

// Java 类型 → TypeScript 类型
export const javaToTsType = (javaType: string): string => {
  if (javaType === 'Long' || javaType === 'Integer' || javaType === 'Double' || javaType === 'BigDecimal') return 'number'
  if (javaType === 'Boolean') return 'boolean'
  if (javaType === 'Date') return 'Date'
  return 'string'
}

// 解析 varchar(64) → 64
export const parseColumnLength = (columnType: string): number | undefined => {
  const match = columnType.match(/\((\d+)\)/)
  if (!match) return undefined
  const value = parseInt(match[1], 10)
  return isNaN(value) ? undefined : value
}

// 按列名 + Java 类型推断前端展示控件类型
export const inferHtmlType = (columnName: string, javaType: string, isText: boolean): string => {
  const name = columnName.toLowerCase()
  if (/(image|avatar|photo|cover|icon)/.test(name)) return 'imageUpload'
  if (/(file|attachment)/.test(name)) return 'fileUpload'
  if (isText || /(content|detail|description|remark|intro)/.test(name)) return 'textarea'
  if (javaType === 'Date') return 'datetime'
  if (/(type|status|sex|gender|state|level|flag)$/.test(name) || name.startsWith('is_')) return 'select'
  return 'input'
}

// 是否文本大字段
export const isTextType = (columnType: string): boolean => /text|json|blob/i.test(columnType)
