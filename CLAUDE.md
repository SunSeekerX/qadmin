# qadmin 项目技术约束

按当前任务读取 [CLAUDE_GLOBAL.md](CLAUDE_GLOBAL.md)、本文件及下方目录规则；业务取舍见 [DEC.md](DEC.md)，不预加载全部资料。规则文档与 `DEC.md` 仅在用户明确要求时修改（`DEC.md` 按分类一行一条纯文本，不加编号、日期前缀或列表符号）。

## 操作边界与 Windows 验证环境

- 严格遵守用户指定范围及“只读、不要测试、先停在这里”等指令；Git 仅允许只读查询，禁止 `git add/commit/push/checkout/restore/reset/clean/stash/rebase/merge` 等写操作；根命令 `setup`/`reset`/`up`/`down` 的清库灌数及生产写入、重启、部署均须当次明确授权（操作说明见 [server/README.md](server/README.md)，不构成授权）。
- 本地各语言依赖、编译、lint、类型检查和测试统一使用 Windows 宿主原生工具及缓存（缺少工具可在 Windows 补齐，JS/TS 子项目用 Node.js LTS + `pnpm` 维护锁文件，根 `package.json` 仅转发命令不装依赖），严禁在 WSL/容器/虚拟机另装开发工具链或覆盖 Windows `node_modules`。
- 从 WSL 非交互调用 Windows 程序时优先使用非 PTY 通道；仅在无需 stdin 且未提供输入时加 `< /dev/null`，保留管道、文件重定向和 here-document 输入（禁止用空输入覆盖），PowerShell 加 `-NoProfile -NonInteractive`。
- 测试、构建、类型检查与脚本验证必须单次退出，执行前设置覆盖依赖下载、编译、链接、测试与收尾的整条命令总超时（`go test -timeout`、`vitest run` 不能替代总超时，禁未获准留驻 watch/dev）；执行器须在总超时或取消时回收 Windows 子进程树（优先复用带总超时的 Windows Job Object 托管入口，WSL `timeout` 不替代 Windows 侧回收与退出核验）。中断或结束前须按 PID/父子链精确终止本任务残留子进程树、孤儿 `conhost.exe --headless` 及 `%LOCALAPPDATA%\Temp` 下本次 `go-build*` 目录，严禁按进程名盲杀。
- UI 截图验证复用 `D:/code/ssx/llysc/server_data/dev_tools/browser/run.mjs`，临时产物放入已忽略的 `.agent_tmp/YYYYMMDD_任务名/`。

## 项目概述与按任务路由

- 多后端架构：Go `server_go/`（Gin + GORM + go-redis + viper）为主线，NestJS `server/`（NestJS 11 + TypeORM + ioredis）与 Rust `server_rust/`（Axum + SeaORM + fred + Tokio）保持接口与存储契约兼容；参考后端位于 `servers_ref/`（Python/FastAPI、PHP/Webman、Java/Kotlin/Spring、C#/.NET 及 Ruby/Swift/C++/C，按实际已实现能力维护，不冒充全功能证明）。前端为 `server_admin_ui/`（Vue 3 + Vite + Element Plus + Pinia + UnoCSS）。
- 目录结构：Nest 为 `src/{modules,modules_biz,common,shared}`；Go 为 `internal/{base,app}`、`pkg`、`config`、`cmd/server`；Rust 为 `crates/{core,infra,middleware,mod_system,mod_monitor,app}`；PHP 为 `app/{common,middleware,process,modules,biz/nav}`。系统表 `sys_`、监控表 `mon_`；参考端相对共享目录用 `../../server_data/`。
- 按任务读取：Go 读 `server_go/CLAUDE.md`，Rust 读 `server_rust/CLAUDE.md`，Java/Kotlin 读各自 `servers_ref` 目录规则；前端按 `server_admin_ui/src/admin` 或 `src/client/CLAUDE.md` 读取；测试读 `tests/CLAUDE.md`（写入/动作/破坏性套件保持串行限制）；发布看各端 `Jenkinsfile`/`deploy.sh` 与总控 `server_data/demo_deploy/Jenkinsfile.demo`。

## 后端契约、项目锚点与多端协同

- 配置与时间锚点：配置统一从 Nest `server/src/common/env.ts`、Go `server_go/config/config.go`、Rust `crates/core/src/config.rs`、前端 `src/shared/libs/env.js` 读取（保留 dotenv 与 `NODE_APP_INSTANCE`/pid 例外）。时间经 Nest `common/libs.ts`、前端 `shared/libs/lib.js` 导出 luxon，Go `pkg/utils/time.go`、Rust `core/src/time_utils.rs`，`BIZ_TIMEZONE` 与 `VITE_BIZ_TIMEZONE` 默认 `Asia/Shanghai`，沿用 `bizDateRangeWhere`、`BizBeginToUtc`/`BizEndExclusiveToUtc` 右闭及 DST 语义。
- Redis 与定时协同：Redis key 全部使用 `qadmin:` 前缀（核对入口为 Nest `sys_redis_keys.ts` 与 PHP `app/common/RedisKeys.php`，同步 SCAN pattern、在线 strip 与监控分组）；`clearCacheAll` 仅清 `qadmin:admin/captcha/sys`，不清 `workers/lock` 运行态。Worker 注册 `qadmin:workers` Hash（带语言标识与心跳，僵尸惰性清理）；Cron 每分钟抢 `qadmin:lock:cron:{jobId}:{unixMinute}`（`SET NX PX 90000`，显式设业务时区；已知例外：C# 锁仅在 C# 间互斥，Kotlin 部署专职 cron）。
- i18n 与错误码：使用自研 `server/src/common/i18n`（禁引 `nestjs-i18n`），业务异常经 `bizError('CODE')` 同步 `error_code.ts` 与 `locales.ts` 各语言 catalog；响应 `{code, msg, errCode?}` 保持 200/401/500 语义，`ValidationPipe` 翻译 `validation.*`；由 `I18N_ENABLED`/`I18N_FORCE_LANG`/`I18N_DEFAULT_LANG` 控制（默认 `Accept-Language` 协商、`zh-CN`）。
- ORM 边界：普通关系库 CRUD、关联批写、分页与名称补全优先复用现有实体及 GORM、TypeORM/QueryBuilder、SeaORM；原生 SQL 仅限诊断、ClickHouse、复杂聚合与原子批量累加（严格参数化 + 动态表列/排序白名单，禁把原子更新退化为逐行 save 或读后整列回写）。

## 表结构与初始化规则

- 表结构与种子直接维护在 `server_data/shared/mysql/init.sql`（不建增量迁移，不套用 `llysc` 迁移制度；后台结构检查仅展示差异、不自动执行），实体须与 `init.sql` 的 `nullable/NOT NULL`、`int/bigint`、列 `comment` 及 `@Index` 逐字对齐（时间列用 `datetime DEFAULT NULL`，不用 `datetime(6)`/`CURRENT_TIMESTAMP`，种子时间用 UTC；`DB_SYNCHRONIZE` 开发 `true`、生产 `false`）。
- ClickHouse DDL 位于 `server_data/shared/clickhouse/clickhouse_ddl.sql`（`dev=qadmin_dev`、`prod=qadmin`），仅做异步分析，缺失不阻断运行、不参与业务决策。

## 前端交互与分页规则

- 统一虚拟表格：全部数据表、弹窗、嵌套表和固定小表接入共享动态行高虚拟核心（独立 Host 执行列 slot，更新不重建列声明或编辑焦点行，无普通表 fallback；正文/邮件/导出与已有手机卡片保留原语义）。分页、总数与统计居表格上方靠左（上下 4px），PC 与手机逐列同宽（首次手机进入同用 PC 默认列宽，放不下时表内横滚），桌面主表 `flex-1 min-h-0` 填满余高，手机主表高约 80% 视口表内滚动，弹窗与嵌套表外框稳定、头尾常驻。
- 样式、尺寸与控件：管理端优先 UnoCSS 原子类；EP 全局尺寸经 `app.use(ElementPlus, computed(...))` 收口（默认 `small` 12px，禁组件写死 `small/default` 或封装默认 `size`，登录/注册 `large` 例外，自造件用 `useFormSize`）；输入/下拉用 `field-w-N` 随 `--admin-field-scale` 缩放，表单标签单行，分页条数框不截断“条/页”；日期时间完整单行自适应宽度（禁固定 `210px` 或截断）。
- 工具栏、操作列与业务件：搜索区占内容区可用宽度并与操作成组换行（用户管理刷新与显隐列居搜索首行右侧）；操作列用 `table-action-cell`、`align=left`、`table-action-row`/`table-action-stack`（4px 基础 gap，完整行至少容 3 个带文字按钮，左对齐换行）；选人复用 `user_picker_panel.vue`/`user_select.vue`；审计展示操作人与对象可读名称及字段前后值（历史快照优先）；长配置页保存用顶部 sticky 的 `views/biz/components/save_fab.vue`；仪表盘用实例卡片，Go/Nest/Rust 主线走 `/monitor/dashboard/stream` SSE（失败不回退轮询），其余参考后端保留 5 秒定时读取并标“定时更新”。
- 分页器：增长型列表走服务端筛选与稳定排序后分页（条件变化重置页码/游标）；档位 `10/20/30/50/100/200/300/500/1000` 由 `pagination_page_sizes_admin` 控制，登录时 `permission.js` 载入，`page_pref.js` 的 `initPageSize` + `<pagination storage-key>`（或裸 `el-pagination` 绑 `pageSizes` + `savePageSize` 回第 1 页重查）按位置存 `sys_ui_pref`。

## 开发端口与部署约定

- 开发容器仅提供 MySQL（`MALLOC_ARENA_MAX=2`、`mem_limit=3g`）、Redis、CH 与工具客户端；开发端口 Nest `3000`、Go `9721`、Rust `9811`，生产端口 Go `9722`（仅 `production` 环境，改端口须同步 config、Vite 代理、nginx、tests 与文档），Ruby/Swift/C++/C 生产端口 `10012/10112/10212/10312`（前缀 `/api-ruby` 等，Ruby 需 `SECRET_KEY_BASE`）。
- Go/Rust 支持原生二进制与 Docker/Jenkins 双交付（Go `source` 模式由 Jenkins 编译后在目标机装配 `Dockerfile.bin`，不在目标机从零编依赖），前端为 nginx 静态资源；生产配置常驻目标机，凭据不随源码或构建包传输。
- 发布流水线：`sshPublisher` 显式 `failOnError=true, continueOnError=false`，解包/构建失败用 `ERR` trap 清暂存后非零退出；部署锁按后端排队（既定 `flock` 缺失告警策略保持），演示 `reset` 为首个接触目标机的 stage（全局只执行一次、末尾显式检 `currentBuild.result`、非阻塞锁拒绝，任一步失败立即终止且结果不明不自动重试破坏性重建）；涉及结构重建先停共享该库的全部后端，数据清空不可靠容器回滚恢复；无根路由的 Ruby/Swift/C++/C 四端任意 HTTP 响应仅证明存活。
