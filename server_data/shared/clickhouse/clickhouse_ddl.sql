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
    tenant_id UInt32 DEFAULT 0,
    proxy_id UInt32,
    context_key LowCardinality(String),
    success UInt8,
    latency_ms UInt32,
    error_type LowCardinality(String)
) ENGINE = MergeTree()
PARTITION BY toYYYYMM(event_time)
ORDER BY (tenant_id, proxy_id, context_key, event_time)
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
    tenant_id UInt32 DEFAULT 0,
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
ORDER BY (tenant_id, event_time, proxy_id_from)
TTL toDate(event_time) + INTERVAL 30 DAY DELETE
SETTINGS index_granularity = 8192;

-- API access/error observability.
CREATE TABLE IF NOT EXISTS __DB__.mon_api_access_log
(
    `event_time` DateTime64(3, 'UTC'),
    `event_id` String,
    `request_params` String CODEC(ZSTD(3)),
    `user_id` UInt32,
    `runtime` LowCardinality(String),
    `worker_id` LowCardinality(String),
    `method` LowCardinality(String),
    `path` String CODEC(ZSTD(3)),
    `route` String CODEC(ZSTD(3)),
    `query` String CODEC(ZSTD(3)),
    `status_code` UInt16,
    `duration_ms` UInt32,
    `threshold_ms` UInt32,
    `is_slow` UInt8,
    `exemption` String CODEC(ZSTD(3)),
    `aborted` UInt8,
    `client_ip` String,
    `user_agent` String CODEC(ZSTD(3)),
    `trace_id` String,
    `client_request_id` String
)
ENGINE = MergeTree
PARTITION BY toYYYYMMDD(event_time)
ORDER BY (event_time, event_id)
TTL event_time + toIntervalDay(90)
SETTINGS index_granularity = 8192;

CREATE TABLE IF NOT EXISTS __DB__.mon_error_log
(
    `event_time` DateTime64(3),
    `source` LowCardinality(String) DEFAULT '',
    `app` LowCardinality(String) DEFAULT '',
    `runtime` LowCardinality(String) DEFAULT '',
    `error_type` LowCardinality(String) DEFAULT '',
    `fingerprint` String DEFAULT '',
    `message` String CODEC(ZSTD(3)),
    `stack` String CODEC(ZSTD(3)),
    `method` LowCardinality(String) DEFAULT '',
    `path` String DEFAULT '',
    `route` String DEFAULT '',
    `status_code` UInt16 DEFAULT 0,
    `duration_ms` UInt32 DEFAULT 0,
    `trace_id` String DEFAULT '',
    `client_request_id` String DEFAULT '',
    `release` String DEFAULT '',
    `session_id` String DEFAULT '',
    `user_agent` String DEFAULT '',
    `client_ip` String DEFAULT '',
    `metadata` String CODEC(ZSTD(3)),
    `event_id` String DEFAULT '',
    `occurred_at` DateTime64(3) DEFAULT event_time,
    `category` LowCardinality(String) DEFAULT '',
    `business_code` UInt32 DEFAULT 0
)
ENGINE = MergeTree
PARTITION BY toYYYYMM(event_time)
ORDER BY (event_time, event_id)
TTL toDate(event_time) + toIntervalDay(90)
SETTINGS index_granularity = 8192;

-- Frontend performance: raw snapshots 30 days, mergeable hourly histograms 180 days.

CREATE TABLE IF NOT EXISTS __DB__.mon_frontend_event
(
 `occurred_at` DateTime64(3, 'UTC'),
 `updated_at` UInt64,
 `id` String,
 `project` LowCardinality(String),
 `app` LowCardinality(String),
 `environment` LowCardinality(String),
 `release` String,
 `session_id` String,
 `metric` LowCardinality(String),
 `value` Float64,
 `sample_class` LowCardinality(String),
 `sample_rate` Float64,
 `route` String,
 `action` String,
 `device` LowCardinality(String),
 `browser` LowCardinality(String),
 `page_size` UInt16,
 `status` UInt16,
 `request_id` String,
 `trace_id` String,
 `payload` String CODEC(ZSTD(3))
)
ENGINE = ReplacingMergeTree(updated_at)
PARTITION BY toYYYYMM(occurred_at)
ORDER BY (project, app, environment, toDate(occurred_at), id)
TTL toDateTime(occurred_at) + INTERVAL 30 DAY;

CREATE TABLE IF NOT EXISTS __DB__.mon_frontend_hourly
(
 `hour` DateTime('UTC'),
 `revision` UInt64,
 `project` LowCardinality(String), `app` LowCardinality(String), `environment` LowCardinality(String),
 `release` String, `route` String, `action` String,
 `metric` LowCardinality(String), `device` LowCardinality(String), `browser` LowCardinality(String),
 `page_size` UInt16, `count` UInt64, `error_count` UInt64, `maximum` Float64, `buckets` Array(UInt32), `counts` Array(UInt64)
)
ENGINE = ReplacingMergeTree(revision)
PARTITION BY toYYYYMM(hour)
ORDER BY (hour, project, app, environment, route, metric, revision, release, action, device, browser, page_size)
TTL hour + INTERVAL 180 DAY;
CREATE TABLE IF NOT EXISTS __DB__.mon_frontend_hour_commit
(
 `hour` DateTime('UTC'), `revision` UInt64
)
ENGINE = ReplacingMergeTree(revision)
PARTITION BY toYYYYMM(hour)
ORDER BY hour
TTL hour + INTERVAL 180 DAY;
