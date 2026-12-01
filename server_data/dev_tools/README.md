# 本地初始化

根 setup / reset 由 initialize.mjs 启动既有开发服务，再并行运行 MySQL 种子与 ClickHouse DDL；reset 同时清理本地 Redis。保留 init.sql、migrate_pending.sql 和 CH setup/reset 的原有语义。每项读取容器真实退出码，等待全部任务结束后返回，不把 docker wait 命令本身成功当作容器任务成功。每个工具容器使用独立名称，只停止本次任务创建的容器。

验证：Windows Node 执行 `node --test server_data/dev_tools/initialize.test.mjs`；该测试替换 Docker，不操作实际开发库。
