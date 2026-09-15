# qadmin 表结构与初始化规则

实体、init.sql、ClickHouse DDL 或初始化流程改动时读取。按根规则的每次发布全量重建政策执行，不引入其他项目的增量迁移；重建或执行命令仍须明确授权。

- [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖：缺失不阻塞启动、不参与业务决策，沿用通用块「ClickHouse 随时可丢」），为 proxy_pool 代理切换/请求日志统计服务，推翻原「本项目无 ClickHouse」；CH 建表人工执行，DDL 在 server_data/shared/clickhouse/clickhouse_ddl.sql（库名 dev=qadmin_dev / prod=qadmin），代码标记见 server/src/common/env.ts、server_go/config/config.go、server_rust/crates/core/src/config.rs

## Entity 与 init.sql 对齐（DB_SYNCHRONIZE 双轨）

- dev DB_SYNCHRONIZE=true、prod false：init.sql 必须与实体逐字对齐，否则 dev 每次启动 churn。时间列写 datetime DEFAULT NULL（禁 datetime(6) ... CURRENT_TIMESTAMP）；索引要 dev 保留须在实体加 @Index。新表/列直接改 init.sql + reset（通用块「启动时禁止 DDL」只约束生产）
- init.sql ↔ 实体对齐检查清单（dev churn 三大高频来源，看到 [TypeORM] columns changed in "xxx" 按此逐列排查）：① 可空性——实体属性不带 nullable: true 即 NOT NULL，init.sql 对应列必须写 NOT NULL（@Column({ default: '' }) 等价 NOT NULL DEFAULT ''，漏写 NOT NULL 必 churn）；② 整型宽度——@PrimaryGeneratedColumn 及无显式 type 的数字列 TypeORM 默认 int，init.sql 勿写成 bigint；③ column comment——TypeORM 在 MySQL 下会比对列 comment，须与实体 comment: 逐字一致（含括号内说明、中文全角括号 （）、斜杠两侧空格），实体里的行内 // 注释不是 comment，别误抄进 init.sql
- init.sql 种子数据的时间列一律写 UTC 值（通用块「时区」的本项目补充）
