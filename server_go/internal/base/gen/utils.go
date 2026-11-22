package gen

import (
	"regexp"
	"strconv"
	"strings"
)

// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）。对齐 NestJS gen_utils.ts

// 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
var baseColumns = map[string]bool{
	"create_time": true, "update_time": true, "create_by": true, "update_by": true,
	"remark": true, "version": true, "del_flag": true, "tenant_id": true,
}

func IsBaseColumn(name string) bool { return baseColumns[name] }

var stripPrefixes = []string{"sys_", "biz_", "infra_", "gen_", "t_"}

func stripTablePrefix(tableName string) string {
	for _, p := range stripPrefixes {
		if strings.HasPrefix(tableName, p) {
			return tableName[len(p):]
		}
	}
	return tableName
}

var camelRe = regexp.MustCompile(`_([a-z0-9])`)

// snake_case → camelCase
func toCamelCase(s string) string {
	return camelRe.ReplaceAllStringFunc(s, func(m string) string {
		return strings.ToUpper(m[1:])
	})
}

// snake_case → PascalCase
func toPascalCase(s string) string {
	camel := toCamelCase(s)
	if camel == "" {
		return camel
	}
	return strings.ToUpper(camel[:1]) + camel[1:]
}

// MySQL 列类型 → RuoYi 风格类型标识（前端字段编辑下拉用的就是这套值）
func mysqlToJavaType(columnType string) string {
	t := strings.ToLower(columnType)
	switch {
	case strings.HasPrefix(t, "bigint"):
		return "Long"
	case strings.HasPrefix(t, "int"), strings.HasPrefix(t, "tinyint"), strings.HasPrefix(t, "smallint"), strings.HasPrefix(t, "mediumint"):
		return "Integer"
	case strings.HasPrefix(t, "decimal"), strings.HasPrefix(t, "numeric"):
		return "BigDecimal"
	case strings.HasPrefix(t, "float"), strings.HasPrefix(t, "double"):
		return "Double"
	case strings.HasPrefix(t, "bit"), strings.HasPrefix(t, "bool"):
		return "Boolean"
	case strings.HasPrefix(t, "date"), strings.HasPrefix(t, "time"), strings.HasPrefix(t, "timestamp"), strings.HasPrefix(t, "year"):
		return "Date"
	default:
		return "String"
	}
}

// 类型标识 → Go 类型
func javaToGoType(javaType string) string {
	switch javaType {
	case "Long":
		return "int64"
	case "Integer":
		return "int"
	case "Double", "BigDecimal":
		return "float64"
	case "Boolean":
		return "bool"
	case "Date":
		return "types.FlexTime"
	default:
		return "string"
	}
}

// 类型标识 → TypeScript 类型
func javaToTsType(javaType string) string {
	switch javaType {
	case "Long", "Integer", "Double", "BigDecimal":
		return "number"
	case "Boolean":
		return "boolean"
	case "Date":
		return "Date"
	default:
		return "string"
	}
}

var lenRe = regexp.MustCompile(`\((\d+)\)`)

// 解析 varchar(64) → 64；无则 0
func parseColumnLength(columnType string) int {
	m := lenRe.FindStringSubmatch(columnType)
	if m == nil {
		return 0
	}
	n, err := strconv.Atoi(m[1])
	if err != nil {
		return 0
	}
	return n
}

var (
	imageRe = regexp.MustCompile(`(image|avatar|photo|cover|icon)`)
	fileRe  = regexp.MustCompile(`(file|attachment)`)
	textRe  = regexp.MustCompile(`(content|detail|description|remark|intro)`)
	selRe   = regexp.MustCompile(`(type|status|sex|gender|state|level|flag)$`)
	textTy  = regexp.MustCompile(`(?i)text|json|blob`)
)

// 按列名 + 类型推断前端展示控件类型
func inferHtmlType(columnName, javaType string, isText bool) string {
	name := strings.ToLower(columnName)
	switch {
	case imageRe.MatchString(name):
		return "imageUpload"
	case fileRe.MatchString(name):
		return "fileUpload"
	case isText || textRe.MatchString(name):
		return "textarea"
	case javaType == "Date":
		return "datetime"
	case selRe.MatchString(name) || strings.HasPrefix(name, "is_"):
		return "select"
	default:
		return "input"
	}
}

// 是否文本大字段
func isTextType(columnType string) bool { return textTy.MatchString(columnType) }
