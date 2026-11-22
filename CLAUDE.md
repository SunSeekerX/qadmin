# qadmin 项目技术约束

先读 [AGENTS.md](AGENTS.md)，再按任务读 [CLAUDE_GLOBAL.md](CLAUDE_GLOBAL.md)、本文件和目录规则。业务取舍见 [DEC.md](DEC.md)，不预加载全部资料。

## 项目概述

- Go `server_go/` 为主线，NestJS `server/` 与 Rust `server_rust/` 保持接口和存储契约兼容，其他语言在 `servers_ref/` 按已实现能力维护。
- 多后端共享 MySQL、Redis 和分析用 ClickHouse；前端为 Vue 3、Vite、Element Plus、Pinia。结构以 `server_data/shared/mysql/init.sql` 为准。
- 本项目发布全量重建的取舍见 DEC；表结构、种子直接维护 init.sql，不新建增量迁移文件，不套用 llysc 的迁移制度。
- 根 `package.json` 仅转发开发命令，无 Node 依赖，不在根安装依赖或维护锁文件；JS/TS 子项目使用 Windows Node.js LTS、pnpm 及各自锁文件。

## qadmin 后端契约与项目锚点

- Nest：NestJS 11 + TypeORM + ioredis；Go：Gin + GORM + go-redis + viper；Rust：Axum + SeaORM + fred + Tokio，版本以各端清单为准。
- 参考后端包括 Python/FastAPI、PHP/Webman、Java/Kotlin/Spring、C#/.NET，以及 Ruby、Swift、C++、C；不能把参考实现状态视为全功能证明。
- Nest 层次为 src/modules、modules_biz、common、shared；Go 为 internal/base、internal/app、pkg、config、cmd/server。
- Rust 基础设施为 crates/core、infra、middleware，功能为 mod_system、mod_monitor，app 装配；PHP 使用 app/common、middleware、process、modules、biz/nav。
- 系统表 sys_、监控表 mon_；参考端 cwd 相对共享目录用 `../../server_data/`，根执行路径和绝对 ROOT 引用保持原语义。
- 配置只从统一入口读取：Nest `server/src/common/env.ts`，Go `server_go/config/config.go`，Rust `crates/core/src/config.rs`，前端 `src/shared/libs/env.js`。
- dotenv 引导和 NODE_APP_INSTANCE/pid worker 身份沿原例外；业务代码不散落读取环境变量。
- 时间库统一经 Nest common/libs.ts、前端 shared/libs/lib.js 导出 luxon；后端 BIZ_TIMEZONE 与前端 VITE_BIZ_TIMEZONE 配同一 IANA 值，默认 Asia/Shanghai。
- Go 时间入口 pkg/utils/time.go，Rust core/src/time_utils.rs；日期范围用既有 bizDateRangeWhere、BizBeginToUtc/BizEndExclusiveToUtc 等，保留可选起止、右闭及 DST 语义。

### 多后端架构与协同契约

- Redis key 全部使用 qadmin: 前缀，Nest sys_redis_keys.ts 为核对入口，PHP 为 app/common/RedisKeys.php；同步硬编码、SCAN pattern、在线 strip 和监控分组。
- clearCacheAll 仅清 qadmin:admin/captcha/sys，不清 workers/lock 运行态；命名、协同结构、i18n 错误码和 catalog 各端逐字一致。
- Worker 注册至 qadmin:workers Hash，workerId 带语言标识及心跳，僵尸惰性清理，在线列表跨语言聚合。
- Cron 每分钟抢 qadmin:lock:cron:{jobId}:{unixMinute}，SET NX PX90s；未实现 handler 的端跳过，显式设置业务时区。
- 已确认例外：C# 锁只在 C# 间互斥，Kotlin 部署专职 cron；并存部署必须保留该边界，不宣称所有端天然互斥。
- 新业务优先 Go；共享契约修改同步直接相关后端，参考端的已确认能力差异单列，结构检查仅展示差异、不自动执行。

### i18n 与错误码契约

- 使用自研 server/src/common/i18n，不引 nestjs-i18n；业务异常经 bizError('CODE')，新增语义码同步 error_code.ts 和 locales.ts 各语言 catalog。
- 响应 {code,msg,errCode?}：code 的 200/401/500 成功/重登语义不变，msg 按请求语言，errCode 仅 bizError 异常携带。
- ValidationPipe exceptionFactory 按 class-validator 约束名翻译 validation.*，DTO 可显式 catalog key 覆盖，不硬编码中文业务异常。
- 默认 Accept-Language 协商；I18N_ENABLED、I18N_FORCE_LANG、I18N_DEFAULT_LANG 统一控制，默认语言 zh-CN。相同请求各端语义码、catalog 和文案一致。

## qadmin 表结构与初始化规则

- MySQL init.sql 与实体逐字对齐；新增表列直接改 init.sql，重建执行须授权。CH DDL 为 server_data/shared/clickhouse/clickhouse_ddl.sql，dev=qadmin_dev、prod=qadmin。
- DB_SYNCHRONIZE 开发 true、生产 false；时间列 datetime DEFAULT NULL，不用 datetime(6)/CURRENT_TIMESTAMP，需保留的索引同步实体 @Index。
- 核对 nullable/NOT NULL、int 与 bigint、column comment 的逐字一致性；实体行内注释不冒充列 comment，种子时间使用 UTC。
- CH 只做分析，缺失不阻断运行、不参与业务决策；弱依赖不等于允许重建其他项目的库。

## qadmin 前端交互与分页规则

- 列声明由独立 Host 执行原 slot 函数,支持内联回调、对象参数和条件列;行数据、选择及窗口更新不反复创建列声明,避免渲染反馈循环。
- 全部数据表格视图、弹窗、嵌套表和固定小表统一采用共享动态行高虚拟表格；正文、邮件和导出保留原语义，已有用户端手机卡片保留。分页、总数及本表统计放表格上方，保留业务选择、排序、编辑焦点与失败回显。
- 手机主列表约 80% 视口高，仅调整表格高度，不改变顶部工具区及页面外壳交互；列宽与 PC 逐列一致，首次手机进入使用 PC 默认宽度，放不下时保留内部横滚。弹窗及嵌套表保留已有容器约束。
- 量化验收分别记录本项目组件/DOM 数、首屏/切换/操作耗时及未验证项，编译、隔离浏览器和完整本地页面分开；不沿用其他项目的性能结果宣称已完成。

- 管理端规则只用于 admin，client 另读所属规则。CSS 优先原子类，复杂选择器、动画和组件穿透才用 scss，不新增可由原子类表达的 scoped 样式。
- Element Plus 全局尺寸经 app.use(ElementPlus, computed(...)) 收口，函数式服务也须随档位变化；禁止组件固定 small/default 和封装默认 size，登录/注册 large 例外。
- 自造控件复用 useFormSize；默认 small，密集表格/筛选使用 12px 的例外见 DEC。输入类宽度用 field-w-N 随 --admin-field-scale 缩放，纯展示仍可 w-N。
- 完整日期时间单行，宽度覆盖字号、尺寸、padding、排序和复制按钮，不固定 210px、不截断/tooltip；普通、嵌套、虚拟表格同口径。
- 表格按内容收宽，限宽导致横滚时使用可用空间；确实放不下才内部横滚，不隐藏滚动条。桌面 flex/min-height 链让表格填剩余高度，分页和操作常驻。
- 历史、日志、异步详情和选择弹窗外框稳定，加载、空态、错误及切页签不伸缩；短表单紧凑，手机表格内部滚动并沿用页面原有外壳。
- 搜索与操作分组，空间不足整组换行；table-toolbar/RightToolbar 沿用全局密度，按钮有文字，单条操作在操作列。
- 操作列 table-action-cell、align=left；按钮组 table-action-row、多组 table-action-stack，完整行至少 3 个带文字按钮、实际不足或末行按实际数量，左对齐自然换行，基础 gap 4px 随密度缩放并清相邻 margin。
- 系统选人用 user_picker_panel.vue/user_select.vue，服务端分页搜索账号/手机，显示昵称和账号，保留跨页选择；角色分配在当前页，常用路径最多三层。
- 审计展示操作人与对象、可读名称、字段前后值；历史快照优先，当前资料仅辅助，缺历史名称保留编号，名称按当前分页批量补全。
- 长配置表单保存使用 views/biz/components/save_fab.vue，内容区顶部文档流占位并 sticky，不 fixed 视口或埋在尾部；核对 tabs overflow，侧栏保留定位 pill。

### 分页器

- 增长型列表服务端有界分页，先筛选/稳定排序再分页；筛选、排序或条数变化重置页码/游标，游标支持前后页，不固定截断或全量加载。
- 档位 10/20/30/50/100/200/300/500/1000，由 pagination_page_sizes_admin 控制，缺失/非法时用全集；记忆及个人偏好取舍见 DEC。
- 每个位置唯一 storage key；登录后 permission.js 载入配置与偏好，page_pref.js 的 initPageSize 初始化，pagination 传 storage-key。
- 裸 el-pagination 绑定 pageSizes 与 savePageSize；只有 current-change 时 size-change 须回第一页重查，已有 pagination 回调不重复查询。

## qadmin 开发与部署约定

- 本地各语言依赖、编译和测试使用 Windows 宿主工具及缓存，缺少工具可在 Windows 补齐；WSL 只调用，不在 WSL/容器/虚拟机另装开发工具链。
- 开发 Docker 编排仅提供 MySQL、Redis、CH 及工具客户端；旧容器内热重载方案不覆盖当前宿主开发要求，生产镜像仍按现有发布链。
- 根命令 setup/reset/up/down 的副作用见 server/README.md；setup 建库并灌种子，reset 清 MySQL/Redis/CH，执行仍须专项授权。
- dev MySQL 使用 MALLOC_ARENA_MAX=2、mem_limit=3g。开发端口 Nest 3000、Go 9721、Rust 9811；Go 生产 9722，仅 production 环境。
- Go 改端口须同时核对 config、Vite HTTP/WS 代理、nginx、tests 环境及文档；其余后端环境和端口以各端配置为准。
- Go/Rust 可交付原生二进制，也保留 Docker/Jenkins；其他参考端沿既有 Docker 流程，前端为 nginx 静态资源，C/C++/Swift 可补原生交付。
- 各 deploy.sh 共用 source/image、健康检查、失败回滚契约；Go source 指 Jenkins 编译后目标机装配 Dockerfile.bin，不在目标机从零编译依赖。
- 远程 sshPublisher 显式 failOnError=true、continueOnError=false；source 解包/构建失败用 ERR trap 清本次暂存后非零退出。
- demo 重建全局只执行一次，各端 deploy.sh 不碰共享数据；reset 任一步失败立即终止流水线，超时结果不明不自动重试破坏性重建。
- reset 是首个接触目标机的 stage，末尾显式检查 currentBuild.result 并 error；新增前置远程步骤须重新核对该前提，不能只依赖插件标失败。
- 部署锁按后端排队，reset 非阻塞拒绝；既定 flock 缺失告警策略保持。配置常驻目标机，生产凭据不随源码或构建包传输。
- 有结构/重建操作先停共享该库的后端，再完成重建和发布；普通无结构发布沿蓝绿及健康检查。数据清空不可回滚，不以容器回滚声称已恢复数据。
- Ruby/Swift/C++/C 生产端口分别 10012/10112/10212/10312，前缀 /api-ruby 等；无根路由的四端任意 HTTP 响应仅证明存活，Ruby 需 SECRET_KEY_BASE。

## 按任务读取目录规则与资料

- Go 读 server_go/CLAUDE.md，Rust 读 server_rust/CLAUDE.md；Java/Kotlin 读各自 servers_ref 目录规则，其他路径按现有嵌套规则读取。
- 前端按 server_admin_ui/src/admin 或 src/client 读取所属规则；测试读 tests/CLAUDE.md，写入/动作/破坏性套件的串行限制继续有效。
- 开发入口见 server/README.md；发布入口为各端 Jenkinsfile/deploy.sh，演示总控为 server_data/demo_deploy/Jenkinsfile.demo；命令不构成执行授权。

## 决策维护

- 业务目标、产品取舍和已接受代价集中到 `DEC.md`，按分类一行一条纯文本，不加编号、日期前缀、列表符号或固定字段；技术约束留在本文件。
- 仅用户明确要求时创建或更新决策记录，不将代码现状、技术修复或临时授权自动记为长期决定；已有代码决策标记仅作历史定位，改变行为前核对当前决定。

## 表格阅读与操作顺序

- 界面按从上到下、从左到右的阅读和操作顺序排列。分页默认居左；同排有统计时分页在前、统计在右，窄屏按同一顺序自然换行。
- 分页外层默认上下各 4px、左右不额外留白，随既有密度缩放，保留字号和点击区域。
- 表格按内容收宽，列宽以完整显示所需为准，小幅调整；右侧可留白，不为用完空间拉宽地址或强制铺满。
- 异步检测结果接在已有状态同行，保留结果及错误详情，不因新增提示单独撑高整行；空间不足自然换行。
