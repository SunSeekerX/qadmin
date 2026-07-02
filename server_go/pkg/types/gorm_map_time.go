package types

import (
	"fmt"
	"reflect"
	"time"

	"gorm.io/gorm"

	"server_go/pkg/utils"
)

var (
	goTimeType   = reflect.TypeFor[time.Time]()
	flexTimeType = reflect.TypeFor[FlexTime]()
)

// RegisterMapTimeNormalizer 注册全局 Update 回调：请求 JSON 绑成 map[string]interface{} 直传 GORM Updates 时，
// 时间列的值仍是字符串（前端回显的 RFC3339 / 表单的业务时区裸格式），GORM 对 raw map 不做类型转换，
// 字符串直通 SQL 触发 MySQL 1292。在 SQL 构建前按 schema 把字符串统一解析成 time.Time，空串转 NULL。
// [人工决策-2026-06-11 17:14:23] create_time/update_time 是服务端代码显式控制的审计字段，禁止客户端写入：
// 只放行 time.Time/FlexTime 类型的值（服务端在 service 里设的就是这些类型；客户端 JSON 只能产出
// string/null/number 等，一律丢弃不入库）。NestJS 端等价防护为 common/utils.ts 的 stripAuditFields
func RegisterMapTimeNormalizer(db *gorm.DB) error {
	return db.Callback().Update().Before("gorm:update").Register("qadmin:normalize_map_time", normalizeMapTimeValues)
}

func normalizeMapTimeValues(db *gorm.DB) {
	updates, ok := db.Statement.Dest.(map[string]any)
	if !ok || db.Statement.Schema == nil {
		return
	}
	for key, value := range updates {
		// 与 GORM 构建 SQL 时相同的 key→字段解析（兼容 camelCase/snake_case）
		field := db.Statement.Schema.LookUpField(key)
		if field == nil {
			continue
		}
		if field.DBName == "create_time" || field.DBName == "update_time" {
			// 审计字段只放行服务端代码设置的时间类型值，客户端 JSON（string/null/number 等）产不出这些类型
			switch value.(type) {
			case time.Time, *time.Time, FlexTime, *FlexTime:
			default:
				delete(updates, key)
			}
			continue
		}
		str, isString := value.(string)
		if !isString {
			continue
		}
		fieldType := field.IndirectFieldType
		if fieldType != goTimeType && fieldType != flexTimeType {
			continue
		}
		if str == "" {
			updates[key] = nil
			continue
		}
		parsed := utils.ParseTimeString(str)
		if parsed == nil {
			db.AddError(fmt.Errorf("时间字段 %s 的值无法解析: %q", key, str))
			return
		}
		updates[key] = *parsed
	}
}
