# CLAUDE.md - server_go

## 项目概述

Go 为主线后端，NestJS/Rust 保持接口与存储契约兼容，共享 MySQL + Redis。结构以 init.sql 为基准。系统表 sys_ 前缀，监控表 mon_ 前缀。

## 业务模块（internal/biz/，全量对齐 NestJS）

- nav：导航管理（全局表，无租户隔离）
- tenant：多租户。context 存于 *gin.Context（无 ALS），SecurityGuard/PlatformAdminGuard/TenantIgnore 中间件
- gen：代码生成器，产出 Go(Gin+GORM) + Vue 模板（NestJS 产 NestJS+Vue），沙箱目录 codegen-output
- i18n 错误码契约在 pkg/i18n/（catalog 与 NestJS 逐字一致，跨后端契约）；BizError 延迟渲染（service 不传 ctx，到 handler 边界按 lang 渲染）

## 常见坑（实战教训）

### GORM raw map Updates 不会序列化 JSON 列

TypeORM 自动序列化 JSON 列，GORM 的 Updates(map[string]interface{}) 不会：裸 map/[]interface{} 直传 mysql driver 报 unsupported type。必须先 json.Marshal 成 []byte/string，或用实现了 driver.Valuer 的 types.JSONMap/types.JSONArray。

### GORM raw map Updates 不会转换时间字符串

时间列的字符串值已由全局 Update 回调统一解析，create_time/update_time 只放行服务端设置的 time.Time/FlexTime 值（pkg/types/gorm_map_time.go，详见注释）；Table("xxx").Updates(map) 无 schema 不被覆盖，时间值必须传 time.Time。北京时间字符串 → UTC 统一转换函数：pkg/utils/time.go 的 ParseTimeString。

## 常用命令

go run ./cmd/server        # 开发运行
go build ./cmd/server      # 构建
go test ./...              # 全量测试
go run ./cmd/schema_baseline # 修改 init.sql 后重新生成 Nest/Rust 共用的结构投影；不连接数据库
make dev                   # 热重载（需要 air）
