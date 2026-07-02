-- ClickHouse 建表基线（代理池模块，仅分析用，弱依赖）
-- [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖），推翻 CLAUDE.md「本项目无 ClickHouse」
-- [人工决策-2026-06-21 13:47:41] 库名改为占位符 __DB__ 模板：每个环境只建自己那个库（dev=qadmin_dev、prod=qadmin），
--   不再「prod 建模板表 + dev AS 派生」。理由：本地只要 qadmin_dev（不建 qadmin），且消除 dev 表依赖 qadmin 模板的耦合——
--   原耦合导致 reset 想刷新 dev 表结构就得动 qadmin，而 Rust 默认连 qadmin（config.rs/proxy_pool_sync.rs），动它有回归风险。
-- 表名与 MySQL 保持一致的 biz_proxy_ 前缀。移植自 llysc。
--
-- 人工执行（项目禁止启动期 DDL）。加载时把 __DB__ 替换为目标库名：
--   开发: sed 's/__DB__/qadmin_dev/g' server_data/shared/clickhouse/clickhouse_ddl.sql | clickhouse-client --multiquery
--   生产: sed 's/__DB__/qadmin/g'     server_data/shared/clickhouse/clickhouse_ddl.sql | clickhouse-client --multiquery
-- 开发环境由仓库根 npm 命令自动加载（已内置上面的替换）：
--   npm run setup   起 CH + 建 qadmin_dev 表（CREATE IF NOT EXISTS，保留数据）
--   npm run reset   DROP qadmin_dev 后重建空表（清空开发库分析数据，刷新到当前 schema）
-- 改了下面的表结构后，reset 会直接重建到最新定义（dev 表是独立定义、不再 AS 派生）。

CREATE DATABASE IF NOT EXISTS __DB__;

-- 代理请求级明细 (支持分钟级 sparkline、分位数、错误分类)
CREATE TABLE IF NOT EXISTS __DB__.biz_proxy_request_log (
    event_time DateTime,
    proxy_id UInt32,
    context_key LowCardinality(String),
    success UInt8,
    latency_ms UInt32,
    error_type LowCardinality(String)
) ENGINE = MergeTree()
PARTITION BY toYYYYMM(event_time)
ORDER BY (proxy_id, context_key, event_time)
TTL event_time + INTERVAL 90 DAY DELETE
SETTINGS index_granularity = 8192;

-- Cron 任务执行日志（cron tracker 写入，非高频任务每次执行记一条）
CREATE TABLE IF NOT EXISTS __DB__.qadmin_cron_log (
    task_name LowCardinality(String),
    task_group LowCardinality(String),
    started_at DateTime,
    finished_at Nullable(DateTime),
    duration_ms UInt32,
    success UInt8,
    error_message Nullable(String),
    details_json Nullable(String)
) ENGINE = MergeTree()
PARTITION BY toYYYYMM(started_at)
ORDER BY (task_name, started_at)
TTL started_at + INTERVAL 7 DAY DELETE
SETTINGS index_granularity = 8192;

-- 代理切换日志
CREATE TABLE IF NOT EXISTS __DB__.biz_proxy_switch_log (
    event_time DateTime64(3),
    proxy_id_from UInt32,
    proxy_id_to UInt32,
    context_key LowCardinality(String),
    switch_source LowCardinality(String),
    channel_id UInt32 DEFAULT 0,
    channel_key_id UInt32 DEFAULT 0,
    reason LowCardinality(String),
    detail String DEFAULT ''
) ENGINE = MergeTree()
PARTITION BY toYYYYMM(event_time)
ORDER BY (event_time, proxy_id_from)
TTL toDate(event_time) + INTERVAL 30 DAY DELETE
SETTINGS index_granularity = 8192;
