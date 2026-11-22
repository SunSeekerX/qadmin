# 前端性能监控

管理入口为系统监控中的前端性能（/admin/frontend_performance）。生产只静默采集、异步上报，不包含开发面板代码或组件详细分析；失败不弹窗、不影响业务。开发构建右下角提供可开关诊断面板。

本项目独立使用 project=qadmin 与 qadmin:monitor:frontend: Redis 命名空间。各后端按 /monitor/frontend/{events,config,summary,alerts} 的共同契约实现，不依赖其他项目运行时，也不把非Go后端请求转给Go。按用户要求扩展现有12端；各语言的编译与真实运行证据分别报告，不能用Go通过代表其他端。

新增性能数据存 ClickHouse：mon_frontend_event 保留30天，mon_frontend_hourly 和 mon_frontend_hour_commit 保留180天。小时聚合采用1%对数桶，合并计数后求百分位，不能平均P75/P95。同一WebVitals ID更新使用最新版本；基础样本与慢诊断分开。管理端基础采样100%，用户端10%会话，开发100%，无回放。

监控是平台级运维能力。查询、配置和告警记录必须通过管理员登录、对应monitor:frontend权限及平台租户边界；普通租户即使误配通配权限也不能读取全平台数据。公共采集入口仅写入有界、受来源校验的数据，不提供管理API Key。

mon_frontend_config 是单行可靠配置。mon_frontend_alert 保存每个稳定问题的持续超标/恢复状态，后台自动评估两个完整窗口、最低样本数及阈值；可靠写入完成才标记去重。已恢复30天无更新记录有界清理。告警在本页面查看，不新建全站通知体系或外部发送渠道。

本项目采用 init.sql + clickhouse_ddl.sql 全量初始化，不引入其他项目的增量迁移。源码已扩展共享基线并重新生成 schema_baseline.json；生成结构投影不连接数据库。实际初始化/重建/生产部署须按项目操作授权执行。

SDK位于 packages/frontend-observability，通过前端所属package的file依赖安装，源码与llysc同版。生产源码映射单独保存到server_admin_ui/.sourcemaps/<release>/<build-id>，不部署到dist；scripts/symbolicate.mjs支持行列或LoAF字符偏移定位。无需增加发布性能门禁。

常用验证：在Windows运行根pnpm test:frontend-sdk、pnpm test:frontend-observability-browser；Go在server_go执行go test ./internal/base/observability -run TestFrontend。前端pnpm build:prod构建必须同时确认dist没有performance_debug_panel和.map。浏览器脚本使用统一Job Object托管，独立profile/端口及产物记录在本项目.agent_tmp，不连接生产。

WebVitals按文档生命周期归属初始路由（BFCache恢复为新的生命周期）；SPA完整内容就绪与业务动作需调用shared/libs/frontend_observability.js的markFrontendRouteReady/beginFrontendAction，不能把afterEach当数据加载完成。当前性能看板已接入显式动作，公共HTTP层覆盖完整正文耗时与流式响应头区别。其他业务页按真正完成点逐步补充自定义动作。

浏览器验证使用本地采集收据，不代替真实Go/Nest/Rust数据库或完整登录验证。生产构建不等于已部署生产。
