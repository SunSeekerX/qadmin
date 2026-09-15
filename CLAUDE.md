# qadmin 项目规则
# 版本: 2026-09-13

任务开始先读取 AGENTS.md 与 CLAUDE_GLOBAL.md；本文件及下列项目引用是 qadmin 技术约束的权威入口，不依赖个人目录中的全局文件。

## 项目概述

qadmin 是开源通用管理后台底座。部署即全新：每次发布清空 MySQL + Redis + ClickHouse，从 init.sql + clickhouse_ddl.sql 重建。因此不存在增量迁移——所有表结构、种子数据直接维护在 server_data/shared/mysql/init.sql，新功能的建表/改表/种子一律改 init.sql 本体，禁止另建迁移文件。

- NestJS server/ 是业务与协议的唯一真值源；Go server_go/、Rust server_rust/ 全量同构，其余 servers_ref/ 后端按当前实现进度与明确能力差异处理。
- server_admin_ui/ 为 Vue 前端。后端 server/ 用 bun 管理依赖，前端用 pnpm；安装由用户执行。
- 共享 MySQL、Redis 和仅用于分析的 ClickHouse；共享契约须同步受影响的全部后端。不得把 llysc 的 Go 优先或增量迁移规则套到本项目。

## 多后端架构与协同契约

- 修改后端业务、接口、配置、时区、Redis、cron、错误码或 i18n 前读取 docs/agent_rules/backend.md，其中包含各运行时角色、项目锚点、协同例外与有效人工决策。
- 跨端契约以 NestJS 为准，Go/Rust 紧跟同构；参考端能力差异和 Kotlin/C# 调度例外按该文件处理，不自行变更决策。

## 按任务读取项目细则

- 实体、种子、MySQL / ClickHouse 初始化与 schema：docs/agent_rules/migrations.md；直接维护 init.sql / DDL，不新增增量迁移。
- 前端控件、尺寸、交互与分页：docs/agent_rules/frontend.md；client 另读 server_admin_ui/src/client/CLAUDE.md。
- 开发环境、端口、Jenkins、Docker、发布交付与重建：docs/agent_rules/deployment.md；操作手册见 DEPLOY.md。
- Go：server_go/CLAUDE.md；Rust：server_rust/CLAUDE.md。
- Java：servers_ref/server_java/CLAUDE.md；Kotlin：servers_ref/server_kotlin/CLAUDE.md。
- 测试设计、修改或执行：tests/CLAUDE.md。测试说明不等于执行授权；写/动作/破坏性套件的串行限制不能被只读对拍替代。
- 进入其他业务目录后读取目标路径上已有的 CLAUDE.md / AGENTS.md；只读本次命中的细则，不预加载全部引用。
