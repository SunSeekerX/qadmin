# 决策记录

一行一条，直接写已确认决定、适用范围和必要代价，不加编号、日期前缀或列表符号；仅分类标题使用 Markdown。
由用户主导维护，仅在明确要求时编辑；记录不代表已经实现、验证或发布，也不延续历史操作授权。技术约束见 CLAUDE.md，协作与权限见 AGENTS.md。

## 架构与数据重建

qadmin 为管理后台底座，采用发布全量重建：清 MySQL、Redis、ClickHouse 后用 init.sql 与 clickhouse_ddl.sql 重建；不引入增量迁移，实际清库仍须当次授权。
Go 为开发主线，NestJS/Rust 保持接口和存储契约兼容；Go/Rust 已不再是仅 system/login/monitor 的纯基座，参考后端按实际能力维护。
Go/Nest/Rust 留仓库根，其他语言放 servers_ref；共享 MySQL/Redis 登录态和契约，参考端能力例外不冒充全量支持。
ClickHouse 用于代理与请求分析，运行时弱依赖，缺失不阻断启动、不参与业务决策。
Redis 全部使用 qadmin: 前缀，替代历史裸 admin:/sys:/captcha:；worker 与 cron 锁仍保留原协同语义。
C# job 锁仅在 C# 间互斥，Kotlin 部署专职 cron；并存时接受并明确这项能力差异。
使用自研 i18n，不引 nestjs-i18n；语言无关 errCode 与 catalog 是各后端共享契约。

## 管理后台与登录

开发/演示保留固定 JWT、默认账号和测试凭据，不擅自随机化；生产真实凭据不在豁免范围。
登录保留“记住密码”的 RSA 可逆浏览器存储和前端解密密钥，不改为只记账号；不豁免跨用户或跨租户读取。
后台默认 small，密集表格和筛选允许 Element Plus 原生 12px，用户可切档；登录/注册可用 large，不套到其他客户端。
管理端分页偏好存 sys_ui_pref、跨设备生效，按位置记忆；不增加匿名 localStorage 路径或个人档位配置，client 按自身规则。
系统用户业务选择按 userId=1 禁选超级管理员，只读日志定位可显式放开，不按账号名判断。

## 开发与发布

本地各语言开发验证使用 Windows 宿主工具链，替代旧“容器内开发、本机零工具链”的选择；生产 Docker 与开发基础设施容器保持各自用途。
Go 端口为开发 9721、生产 9722，仅保留 production；其他后端沿自身生产环境约定，不恢复 Go 的 production_hk/production_ai01。
Go/Rust 支持原生二进制交付，现有多后端 Jenkins/Docker 发布保留；前端为静态资源，不按后端二进制与镜像分类。
演示发布共享数据只重建一次，重建失败停止后续发布；数据清空不可回滚，结果不明不自动重复 reset，后端容器健康回滚只恢复程序。
