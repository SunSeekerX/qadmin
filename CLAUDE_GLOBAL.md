# 通用工程规则
# 版本: 2026-10-23

本文件定义项目内自包含的通用规则，不再作为个人全局文件的逐字镜像。具体业务与技术约束由 CLAUDE.md 及其引用定义，冲突时以项目约束为准；协作和评审边界由 AGENTS.md 定义。

## 基本约定

- 默认中文回复，每次开头称呼 ssx；用户明确指定语言时从其要求。直接说明结果与理由，省略客套。
- 规则文件及其引用默认人工维护，仅在用户明确要求修改时编辑；单次授权不扩展为其他任务的自动维护。
- 已授权任务所需的依赖安装、更新或移除可由 Agent 使用 Windows 工具链执行；包管理器与依赖清单范围见项目规则，沿用现有锁文件，不顺手升级无关依赖。
- 指导文件采用简单纯文字，可使用 # 标题、- 列表和编号列表，不添加装饰、表格或代码围栏。
- 通用规范集中在本文件，项目约束在 CLAUDE.md，业务决策在 DEC.md；模块专属规则与代码判例保留在所属目录或代码注释中，不在多处复制。

## 人工决策

- 仅用户实际确认的决策才在相关代码处标注 [人工决策-yyyy-MM-dd HH:mm:ss]；时间戳用当前北京时间，精确到秒。
- 修改带标记的代码前核对决策是否仍有效；不得擅自变更结论，既有授权已明确覆盖时不重复请求确认。
- 反复发作或造成资损的缺陷须在相关代码处记录原因和约束；未由用户决定的技术修复用普通注释，不能冒充人工决策。
- 只在新增可泛化规则时更新指导文件；新写摘要单条正文不超过 150 字，详细事故经过留在原有代码注释或模块资料，不新增与任务无关的复盘文档。

只应用本次任务相关条款；通用 Skills 不能覆盖项目约束或自动扩大权限。

## 通用工程细则

源码实现、架构调整或代码评审时读取。只应用本次相关条款，不据此重构无关模块；

### 性能与规模（最高优先级）

- 按实际数据上界、增长趋势和性能预算设计；增长型数据需要有界查询、分页、批量或流式处理。固定小表不预设百万级架构，管理后台/统计/导出/定时任务按真实规模判断。
- 每请求/每轮任务的工作量只许随本次涉及的数据增长，禁止随全库规模增长；新增查询/循环/缓存/内存结构前自问「数据到百万/亿级时会怎样」，答不上不算设计完成
- SQL 必须可走索引（WHERE/ORDER BY 对齐索引，拿不准就 EXPLAIN），列表必带 LIMIT，大表深分页用 id/时间游标不用大 OFFSET，禁止无条件全表扫描
- 报表/统计类聚合走分析库或预聚合表，禁止在业务主库大表上实时聚合
- 随用户/流量增长的数据禁止全量物化进内存（有界配置小表进进程内缓存除外，见「三级缓存架构」）；导出/迁移/对账等大结果集用分片或流式
- 只增不删的数据必须带保留策略：日志/流水/快照类表建表时同时定义 TTL/分区/归档方案，没有清理策略不算设计完成（查询问「数据到百万/亿级时会怎样」，存储问同一句）

### 复用优先（先找现成的，禁止造轮子）

- 通用能力按四级阶梯复用，禁止上来就手写：① 搜项目内既有封装/工具 → ② 查已装依赖（package.json / go.mod / Cargo.toml）能否覆盖 → ③ 找社区开源库，选型标准 star 多、近三年仍在维护、契合技术栈 → ④ 都没有才手写，并说明找过哪些、为何不用。适用于重试/限流/LRU/队列/解析/校验/日期/加解密/ID 生成/深合并等一切非业务专属逻辑
- 同一能力全项目只认一个实现：禁止引第二个等价库，禁止在已有库旁再手写一份；热路径引库先评估开销；依赖管理遵守「基本约定」与项目包管理器约束

### 架构决策偏好

- 沿用现有模块边界和依赖方向；优先直接实现，只有职责边界或多个真实消费者证明需要时才抽象。不要为满足“清洁架构”新建空壳层。
- 解耦以实际依赖和可验证收益为准，不为假想复用拆分概念或创建接口。
- 上层做路由分发，下层做领域闭环——上层只知道"交给谁"和"成败"，不感知下层的重试/轮询/池管理
- 跨域行为归上层调度，不属于任何一个子系统
- 下层要上层能力用回调/接口注入，依赖方向单向；禁止循环依赖——出现即说明职责划分有问题，重新划分而非用技术手段绕过
- 核心服务通过接口与外部交互，实现可插拔

### 设计与日志原则

- 错误日志：catch 到的错误必须打印完整堆栈，禁止只打 message 或静默吞掉
- 调试日志：多步骤流程在关键节点（入口/进展/出口/状态变化）留 debug 日志，[模块名] key=value 格式
- 异步分层：热路径非关键写入不 await，打印堆栈后忽略（.catch(e => console.error(e))）；非热路径（定时任务/管理后台/后台任务）必须 await、禁止 fire-and-forget——关键业务错误向调用方传播不得吞，非关键补充记录（审计日志等）catch 打印堆栈后继续；事件回调/Interval 里的异步调用必须 .catch(e => console.error(e)) 防 unhandled rejection
- 防御性代码只加在系统边界（用户输入、外部 API 响应、DB JSON 列、Redis 反序列化），内部数据流信任不防御
- Redis/DB 默认不会失败，不写补偿/重试/降级
- 一切对外网络调用必须显式超时：统一封装给默认超时，禁止无超时的 fetch/连接/查询——漏一个就可能拖垮连接池
- 埋点不许自己制造被测量的延迟：客户端侧计时（发起到回调 resolve）量的是「往返 + event loop 排队」，不是对端耗时。同 tick 内紧跟的阻塞工作（同步 CPU 调用、大对象序列化、另一条 await 链）会把回调推后，测出来的慢是自己造的。埋点与重活必须串行、不同 tick 发出；断言「对端慢」前先用对端自己的统计交叉验证（Redis SLOWLOG、DB 慢查询日志），别只信客户端读数
- 慢阈值按批量规模取：批量操作整批只有一次往返，把这份固定开销摊到条数上算均值，条数少时均值必然虚高、必误报。小批量只看总耗时绝对阈值，均值判定留给条数多到「单条平均慢」确实成立的大批量
- 告警必须自带聚合上限：同一签名的告警按时间窗口折叠（窗口内首条原样、其余累计成一条汇总），签名要掩掉易变段以保证桶数有界。少了这层，一条周期性误报就能把 err.log 刷到几十万行，真实错误从此看不见——告警的价值在于能被读到

## 通用数据与缓存细则

涉及金额、时区、共享状态、数据库、缓存或批量 I/O 时读取；各存储章节仅在采用对应技术时适用。项目迁移与可靠性例外以根 CLAUDE.md 及其引用为准。

### 数据与金额

- 数据库只用最简单的数据类型，禁止数据库关系，用程序关联
- 金额存 DECIMAL、程序内一律 Decimal 库运算，禁止 float 算钱；float 仅允许出现在 Redis 累加计数，且对阈值判定必走 epsilon（「三级缓存架构」浮点条是本条的特例）
- 撤销必须与正向严格对称：正向动了哪个量，反向就只反向那一个，别既补偿一处又回滚另一处（两处等价时 = 重复撤销）。典型「基数 + 已用」记账（剩余 = 基数 − 已用）撤销一笔消费只能二选一：补基数 或 回拨已用，同时做则剩余净增（曾因此被刷余额）
- 支付回调/外部 webhook 必须幂等：按唯一键（订单号/通知 ID）去重，重复通知不得重复入账/重复发货

### 时区

- 服务器/进程/存储恒 UTC；业务时区收口单一变量（项目须提供前后端各一处配置点，默认北京时间 Asia/Shanghai，改这一个变量即全局切换），凡业务时区一律读该变量，禁止散落硬编码时区名或写死偏移（UTC+8/+08:00/28800）。DB 存 UTC、SQL 用 UTC_TIMESTAMP()、前端按业务时区显示；前端提交的业务时区时间由后端统一转换函数转 UTC 存储（项目须提供）
- 区分「绝对时刻」与「业务日界」（混用是时区 bug 反复发作的根因）：绝对时刻（createTime/请求时间/到期时间）UTC 存、只在显示边界转业务时区；两时刻求差与时区无关，不为 diff 转时区。业务日界（"今日/本月"归属、日限额/配额重置、按日聚合的 Redis key/分区、日期筛选）一律按业务时区算，禁止 UTC 日（toISOString().slice(0,10)）或进程本地（setHours(0,0,0,0)）判"今天"
- 日界读写对称 + 跨端一致：同一日界（尤其按日聚合的 Redis key/计数）读写口径必须一致否则记账错位，多后端共存各端同步
- 按业务日分桶在 app 端算：MySQL 禁用 CONVERT_TZ/时区表（命名区未装静默返 NULL），取原始行（时刻+金额）在程序里归桶；ClickHouse 自带时区库用 toTimeZone(业务时区)。少数固定 +8 是协议/上游语义非业务时区（如支付网关时间戳须 GMT+8、上游 key"次日重置"近似），带 [人工决策] 注释保留，切业务时区不动，审查勿当残留"修正"
- 时区存 IANA 名不存偏移（偏移随 DST 变，存名才能还原历史/未来时刻）；接口传时间用 ISO 8601 带时区（...Z/+08:00），禁止裸 naive 字符串（2026-06-27 10:00:00）跨系统传
- 多业务时区产品：日界按该用户/租户的时区算；单时区产品退化为一个全局变量，但日界仍走业务时区不走 UTC/进程本地
- 定时任务：时区感知调度器显式指定 timezone，禁止隐式跟服务器本地或写死偏移；"用户本地某时刻"任务把「本地时间+业务时区」换算成下次 UTC 触发时刻入队（或周期扫描匹配），避开 DST 切换窗口（凌晨 1–3 点）排任务；多端同一 cron 仍抢分布式锁全局只执行一次

### 分布式与缓存（适用 MySQL + Redis + ClickHouse 存储栈）

#### 新增/修改功能时的思考维度

不是每个功能都需要分布式锁/熔断，但必须想过再决定不需要——"不需要"是决策，"没想到"不是：
- 状态放进程内存还是 Redis？多实例同时改会怎样？
- 重复执行有副作用吗？要幂等吗？
- 超时怎么设？会不会一个慢请求拖垮连接池？

#### 数据权威性

- MySQL 是唯一权威数据源（配置/用户/计费/累计统计）；禁止外键/ORM 关系映射，只用最简单的数据类型，表间关联全靠代码
- Redis 随时可丢：缓存层丢了从 MySQL 重建，不可作为持久化依赖；运行态（并发计数/RPM/会话，Redis 即权威）丢了从零自愈。能从 DB 重建的是缓存；只有业务明确允许丢失并从零自愈的状态才归为运行态，不能仅因无法重建就允许丢失
- ClickHouse 随时可丢：只做异步分析写入与报表，不参与业务决策；业务关键数据必落 MySQL，禁止业务逻辑依赖 CH 查询结果

#### 三级缓存架构

请求 → L1 进程内存(~0ns,每实例一份) → L2 Redis(~1ms,全局共享) → L3 MySQL/ClickHouse(~5-50ms,持久化)

- L1 放高频读、低频写、容忍短暂不一致的数据（配置/路由表/定价表）；跨实例强一致状态（并发计数/配额余额）走 L2；L1 不做原子操作。条目会增长的 L1 用 LRU（max+ttl），静态映射用 Map
- 失效广播：Redis Pub/Sub 结构化消息（entity/action/id/patches），按事件语义精细处理（reload/patch/remove/disable），禁止盲刷全量（会读回未持久化的旧状态）；Pub/Sub 丢失靠 TTL 过期自然修复（最终一致）
- Redis 读-改-写必须原子（并发竞争与部署模式无关）：使用原子命令、Lua，或 WATCH + MULTI/EXEC 并处理并发冲突；单独 MULTI/EXEC 不能保护事务外先读后算的结果
- 浮点累加值对精确阈值禁止裸比较：INCRBYFLOAT/HINCRBYFLOAT 累加读回与精确基数（MySQL DECIMAL/业务阈值）比较残留 ~1e-13 误差，裸 >0/>=/== 边界必误判（耗尽判成有余而误放行）。凡「浮点累加计数（余额已用/RPM/并发/配额）对阈值」判定一律 epsilon 容差，阈值对齐业务最小精度（DECIMAL(16,6) 取 1e-6）；同一判定多端口径必须统一（NestJS new Decimal(Redis字符串) 原样保留残差必中招，Go 经 float64 中转一般收敛）。判例见项目代码 [人工决策] 注释
- Redis 禁止无界大 key：单 value、单 Hash/Set/ZSet 的体积与条目数要有上界，会随数据增长的按业务键分片；LRU 管住 L1 条目数，这条管住 L2 单 key 增长

#### 循环内 I/O 批量化（禁止 N+1 串行往返）

- 禁止在循环里逐条 await Redis/DB/Lua。判断三连：集合随数据增长 + 每轮一次网络往返 + 可合并 → 必须批量；按真实数据量校准（十几条不值得批，上千条必须批——曾有项目因启动逐条 seed/readback 数千个 key 卡约 10 秒）。新增「遍历实体读写」的循环前先自问「能 pipeline / CASE WHEN / 批 INSERT 吗」
- 修法：Redis 多 key 读写 → 单次 pipeline()，大集合按 ~200–1000 分片；SQL 逐行 UPDATE → SET col = CASE id WHEN.. THEN.. END ... WHERE id IN(...) 单条；逐行 INSERT/DELETE 见「批量写入规范」；循环内查询去重 → 循环外预载 Map/Set 消 O(N²)，复合键含可变文本用 \u0000 转义作分隔符（勿写裸 NUL 字节，会破坏 grep/git diff）；Lua → pipeline evalsha（不改单条原子性，NOSCRIPT 兜底退单条 EVAL）
- pipeline 错误必须逐项检查（命令错误降级到 result[i][0] 不再自动抛）：计费/配额/状态重建的读 fail-fast 上抛（项目须提供 execOrThrow 式封装），绝不吞成 null/跳过致少算（曾因吞错少回放计费增量致剩余虚高、误放行）；非计费运行态/统计读保留「记日志后跳过」；批量写仅在确认无副作用的确定性数据错误时逐条定位，超时或执行结果未知不得盲目重试
- 不算违规：已分片的批量循环、N 小且固定、对外 API 限速逐调、逐条抢分布式锁、强顺序依赖
- 同一逻辑各语言端都要批量（Go go-redis Pipeline、GORM CASE WHEN/批量 INSERT）

- epsilon 仅用于浮点累计值，整数 RPM、并发或条目计数不套用浮点容差。

## 通用 JS/TS 与 NestJS 细则

修改或评审 JS/TS（含 Vue script）时读取。NestJS 章节仅适用于该运行时，不能把其目录、DTO 或 ORM 约定套给其他语言。

### JS/TS 通用

- 变量完整拼写：groupId/channelId/channelKeyId，禁止 gid/cid/ckid；迭代变量用集合名单数（for (const row of rows)）禁单字母；作用域越大名字越完整，单行 lambda 参数可短名；仅在本次改动范围调整缩写
- 文件名小写，用 _ 连接
- 定义方法用 const 不用 function
- 注释都用单行注释
- 函数能一行返回就一行返回
- 禁止过度封装：一次性简单胶水逻辑优先内联；职责边界和可独立核实的核心纯函数仍按项目分层组织
- 禁止 || 加默认值（除非是外部输入/API），内部配置缺失应直接报错
- 禁止 (xxx as any).prop = value 绕过类型检查
- API 函数必须以 Api 结尾：getXxxApi、createXxxApi、updateXxxApi、deleteXxxApi
- 库导入放顶部，项目内导入放下面，中间空一行
- 第三方基础库（时间/精度等）统一放在 lib 入口文件导出，业务代码从 lib 取；具体选型由项目规定
- 项目内导入超 3 项用命名空间导入：import * as dtos from './upstream_account.dto'，引用处 dtos.CreateXxxDto（npm 库不适用）。仅 Vue 组件在模板作标签时保持命名导入；不为导入便利保留 re-export 桥接。禁止以"导入列表长"为由拆分被导入的文件，导入写法问题用命名空间导入解决
- 导出风格 inline：本地符号在定义处直接 export，禁止文件尾聚合 export { a, b, c }；唯一例外是 lib 入口 re-export 第三方库（export { X } from 'pkg'）
- 环境变量单一入口：process.env/import.meta.env 只在单一配置模块读取并导出 env 对象，业务代码一律从 env 取值，禁止散落 process.env.X（及其 || 默认）；含 OS 环境（HOME/USERPROFILE/APPDATA/XDG_*）与 worker 身份（NODE_APP_INSTANCE/WORKER_COUNT/pm_id/NODE_ENV），派生量从 env 再算；新增配置加 env 模块并按需 fail-fast。后端仅两类例外可直接 process.env：① dotenv 启动引导（早于配置模块）② 子进程环境按白名单动态枚举拷贝；process.pid 是进程 API 不受约束

### NestJS（适用 NestJS + TypeORM + MySQL 技术栈）

#### 导入规范

- 项目内导入用 src/ 前缀；同目录用 ./，同模块一两层 ../ 可用，超两层改 src/（仅调整本次改动涉及的导入）
- 搬迁代码直接更新 import 路径，禁止留 re-export 桩
- 外部依赖库放顶部，项目内导入放下面，中间空一行；空行下按 src/ 绝对路径在前、相对路径在后，不再插空行，段内顺序不强制

#### 控制器与 DTO

- 控制器薄壳：只做 DTO 校验 + 调 Service；查询参数用 DTO 定义（默认值/类型转换/枚举校验用装饰器）
- DTO 装饰器横向写：@ApiProperty({ description: 'xxx' }) @IsString() field: string
- 模块 DTO 集中放单个 *.dto.ts，不按子域拆分，文件大不是拆分理由

#### Entity 与 DB

- @Entity() 必须继承项目统一 BaseEntity（日志表除外）
- 禁止 repo.save(plainObject)——时间由代码显式控制：INSERT 设 createTime/updateTime: new Date()，UPDATE 设 updateTime: new Date()
- 启动时禁止执行 CREATE TABLE/ALTER TABLE 等 DDL，表结构由人工管理

#### 日志规范

- console.error(e) 是追加不是替换：原有带业务上下文的 this.logger.warn/error(...) 保留在其后；原本没 logger 的只加 console.error(e)
- 对外 HTTP 必须走统一封装记录，禁止裸 fetch()（项目须提供统一 HTTP 封装）

#### Redis Key 管理

- 所有 key 集中注册在 Schema Registry（构造函数 + TTL + 容量限制），禁止 service 里硬编码 key 字符串；Hash field 完整拼写（usedQuota 非 uq）camelCase，TTL 在 *RedisKeyTTL 常量管理
- 禁止 Redis KEYS 命令，用 dbsize()/scan() 替代

#### 批量写入规范

- 禁止循环逐条 INSERT/DELETE：批量 INSERT 超 1000 条按 1000 分片（防超 max_allowed_packet），删除用 WHERE id IN (...) 一条 SQL
- 批量去重用 orIgnore()/ON DUPLICATE KEY，不用循环 try-catch 捕获 1062
- 只有确认该批无副作用的确定性数据错误才逐条重试定位；超时、断连等结果未知时不得以 INSERT 原子性推断未写入

#### 开发与调试

- NestJS dev 用 npm run dev，勿用 bun run dev（bun 作父进程时 Windows 下 Ctrl+C 关停日志按 GBK 乱码；bun 只跑应用本体没问题）；链路 = 包装脚本显式用 node 跑 → swc 编译 → --exec bun 跑应用；swc 不做类型检查，交给 IDE
- swagger 不用 CLI 插件（swc 不支持其编译期 transformer），DTO 文档手写 @ApiProperty

## 通用前端细则

修改或评审 Vue 界面时读取。Element Plus 章节只用于采用该库的页面；client 是否使用该库以其目录规则为准，不能据此引入。

### 前端

#### 通用（Vue 技术栈）

- css 用原子化工具类（tailwind 语法系），具体引擎（tailwind/UnoCSS 等）由项目规定
- 时间统一格式化为 YYYY-MM-DD HH:mm:ss，时间库由项目规定（经 lib 入口导出）
- 包管理器由项目 CLAUDE.md 规定
- 文字最小 14px
- 交互优先级：能点击就不让输入；必须输入时做「可选项 + 允许输入」（select + allow-create），不做纯手敲；常用值、枚举、固定选项一律给成可点选的 option
- 已确认不会 reject 的 http_api 封装不重复 try-catch；其他异步调用按实际契约处理
- 导入分组：外部库顶部（@scope/pkg 如 element-plus 算外部），项目内（@/、./、../）在下、中间空一行，@/ 在前相对在后，段内不强制；.vue 只规范 <script> 块
- 导入路径写全后缀：项目内导入一律写到真实文件——目录补 /index.vue 或 /index.js，单文件补 .vue/.js/.ts（TS 不认 .vue 省略解析，会报 Cannot find module）

#### Element Plus（适用 Element Plus 技术栈）

- prop 类型严格匹配：el-input-number 只接受 Number|Null，后端字符串在加载/保存边界转换、转字符串前用 Number.isFinite() 防 "NaN" 写回；el-switch(Boolean)/el-select(匹配 option 值类型)/el-slider(Number) 同理
- 禁用 Element Plus 2.x→3.0 废弃 API（老→新）：group 内 el-radio/el-checkbox 选项值 label→value 且不绑 nil——"全部/不限"档用 value="" 等哨兵、提交时再转回 undefined（:value="undefined" 照样告警；单独 el-checkbox 用 label 作显示文本不告警）；true-label/false-label→true-value/false-value；el-link :underline="false"→underline="never"；el-pagination small→size="small"；el-button type="text"→type="link"；el-dialog/el-drawer #title slot→#header（title prop 不废弃，el-alert/el-menu/el-sub-menu 的 title slot 也不受影响，勿误改）；v-infinite-scroll 指令→el-scrollbar

#### Pinia Store

- 按功能分区，用 // ========== xxx ========== 分隔
- 每个分区：数据 ref 在前，方法紧跟其后
- 导出时拍平，用注释分组
- 调用：store.tags / store.fetchTags() / store.getTagName(id)

## 环境与操作边界

- 各语言的开发验证均使用 Windows 宿主机原生工具链；依赖和所需工具版本可在宿主机安装，安装及检查的授权范围见 AGENTS.md“Windows 宿主机开发验证偏好”。报告实际检查结果与未运行项。
- 可从 WSL 经 cmd.exe、PowerShell 或 Windows 可执行文件调用，在对应 Windows 项目目录运行；首次使用或环境变化时核对实际程序及子进程，Node 的 process.platform 为 win32、Go 的 GOHOSTOS 为 windows。沿用 Windows 依赖、锁文件和缓存，不擅自重配全局环境。
- 不在 WSL、Linux 容器或虚拟机中另装项目依赖或开发工具链，也不用 Linux 工具安装、重建或覆盖 Windows 依赖目录。工具缺失时先在 Windows 宿主机补齐；确有目标平台限制时说明实际未验证范围。
- 本地检查授权不包含数据库重建、共享数据清理、迁移、真实外部服务操作或发布；先查看脚本实际行为，不能因入口是 Windows 程序就扩大权限。
- 手工编辑使用 Edit/apply_patch，不用 Python 等脚本重写；避免无关换行、格式和权限改动。
- WSL 新增或实际改动文件保持 777；仅处理本次明确路径，不递归扩大到无关目录。
- Git 仅允许只读查询；add/commit/push/checkout/restore/reset/clean/stash/rebase/merge 等写操作由用户执行。
- 生产写入、重启、配置变更和部署须有本次操作的明确授权；操作手册不构成执行授权。
