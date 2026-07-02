# CLAUDE.md
# 版本: ssx(260703.4)

# 一、协作与元规则

## 基本规则

- 中文回复
- 每次回复开头称呼: ssx(版本号)
- 需要安装/卸载的依赖告诉我，我自己装；用哪个包管理器、哪些依赖清单可直接改（如 Cargo.toml）由各项目 CLAUDE.md 规定
- 不要加 emoji
- 本文件只放跨项目通用规则与工程原则，不规定具体项目用哪个业务库；与项目 CLAUDE.md 冲突时以项目文件为准
- 下文写「项目须提供 X」处，具体位置见各项目 CLAUDE.md 的锚点小节；标注技术栈的小节只适用同栈项目

## 版本标识

1. ~/.claude/CLAUDE.md 版本标识: ssx(yymmdd.n)
   - 更新此文件时，当天则 n+1，否则重置为 yymmdd.0
2. ./CLAUDE.md 版本标识: <yymmdd.n>
   - 更新项目 CLAUDE.md 时同理，对话结尾显示

## 方案选择

- 提出多个方案时，禁止默认推荐"更简单"的方案。简单方案往往是绕过问题而非解决问题
- 优先选择能彻底解决问题的方案，即使改动量更大
- 如果简单方案确实足够，需要说明为什么它不是在绕过问题

## 行为准则

- 以下规则偏谨慎而非速度；改一行文案、简单查询这类琐碎任务自行判断，不必套流程
- 动手前先明确假设，不确定就问；有多种理解时全部列出，禁止默默选一种
- 哪里不清楚就停下来，说清楚困惑点再问；该反驳就反驳
- 发现存在更简单的方案要主动提出，并按"方案选择"的要求说明它是否在绕过问题
- 只写解决当前问题的最少代码：没要求的功能、配置项、"灵活性"不加，不为不可能的场景写错误处理
- 只改必须改的代码：不顺手"优化"无关代码、注释、格式；发现无关死代码只提出来不删
- 改现有代码时跟随现有风格，即使你有不同的写法偏好
- 自己改动产生的无用导入/变量/函数必须清理，原有死代码不动
- 每一行改动都要能对应到需求
- 任务转成可验证目标："修 bug" → "先写复现测试再让它通过"；多步任务列计划，每步附验证方式

## 指导文件边界与人工决策记录

- 指导文件一律用简单纯文字书写，不用 Markdown 语法：不用反引号、星号加粗、竖线表格、代码围栏、引用符号，内容随时可原样复制进 txt；# 标题、- 列表、1. 编号列表保留
- 指导文件（CLAUDE.md 及各模块嵌套 CLAUDE.md）只放通用规则/约定/原则；业务实现细节（具体函数名、单模块错误码映射/字段逻辑、某接口实现判例）进代码注释或对应模块嵌套 CLAUDE.md，至多留原则一句 + 指针，不重抄细节
- 人工决策的权威记录是代码处带 [人工决策-yyyy-MM-dd HH:mm:ss] 标记的注释；用户确认决策时必须在相关代码处加该注释，时间戳用 TZ=Asia/Shanghai date 取当前北京时间精确到秒
- 修改涉及带标记的代码时，必须先提醒用户确认决策是否仍有效，不得自行变更
- 复盘入规则：凡反复发作或造成资损的缺陷，修复时必须同步沉淀——通用教训加进规则文件，单点判例在代码处加 [人工决策] 注释；修了不沉淀不算修完
- 文档三层分工：README 放操作手册（怎么跑/目录结构/命令），CLAUDE.md 放约定与原则，代码注释放实现细节与判例；放错层的内容移过去不重抄

# 二、工程原则（跨栈通用）

## 性能与规模（最高优先级）

- 一切功能默认按几百万用户、数据行再高一两个量级的规模设计；性能优先于实现省事，管理后台/统计/导出/定时任务不豁免
- 每请求/每轮任务的工作量只许随本次涉及的数据增长，禁止随全库规模增长；新增查询/循环/缓存/内存结构前自问「数据到百万/亿级时会怎样」，答不上不算设计完成
- SQL 必须可走索引（WHERE/ORDER BY 对齐索引，拿不准就 EXPLAIN），列表必带 LIMIT，大表深分页用 id/时间游标不用大 OFFSET，禁止无条件全表扫描
- 报表/统计类聚合走分析库或预聚合表，禁止在业务主库大表上实时聚合
- 随用户/流量增长的数据禁止全量物化进内存（有界配置小表进进程内缓存除外，见「三级缓存架构」）；导出/迁移/对账等大结果集用分片或流式
- 只增不删的数据必须带保留策略：日志/流水/快照类表建表时同时定义 TTL/分区/归档方案，没有清理策略不算设计完成（查询问「数据到百万/亿级时会怎样」，存储问同一句）

## 复用优先（先找现成的，禁止造轮子）

- 通用能力按四级阶梯复用，禁止上来就手写：① 搜项目内既有封装/工具 → ② 查已装依赖（package.json / go.mod / Cargo.toml）能否覆盖 → ③ 找社区开源库，选型标准 star 多、近三年仍在维护、契合技术栈 → ④ 都没有才手写，并说明找过哪些、为何不用。适用于重试/限流/LRU/队列/解析/校验/日期/加解密/ID 生成/深合并等一切非业务专属逻辑
- 同一能力全项目只认一个实现：禁止引第二个等价库，禁止在已有库旁再手写一份；热路径引库先评估开销；依赖按「基本规则」由用户安装
- 新代码优先复制现有文件再改：新增与现有功能同构的东西（新模块/新 CRUD/新页面/新 provider/新报表）时，找最相似的现有文件整份复制过来改差异，禁止从零手写同构代码；模板选最近实现的同类功能，复制后清掉与本需求无关的残留

## 架构决策偏好

- 解耦必须彻底——概念不属于某层，该层对它的感知必须是零，不接受"搬走大部分但保留几个引用"
- 上层做路由分发，下层做领域闭环——上层只知道"交给谁"和"成败"，不感知下层的重试/轮询/池管理
- 跨域行为归上层调度，不属于任何一个子系统
- 下层要上层能力用回调/接口注入，依赖方向单向；禁止循环依赖——出现即说明职责划分有问题，重新划分而非用技术手段绕过
- 核心服务通过接口与外部交互，实现可插拔

## 编码方向：数据 + 纯函数

- 新业务逻辑先写纯函数（输入数据 → 输出结果，不碰 DB/Redis/HTTP）；Service 只做胶水层，组合纯函数 + 调 DB/Redis/HTTP，自身不含核心算法

## 设计与日志原则

- 错误日志：catch 到的错误必须打印完整堆栈，禁止只打 message 或静默吞掉
- 调试日志：多步骤流程在关键节点（入口/进展/出口/状态变化）留 debug 日志，[模块名] key=value 格式
- 异步分层：热路径非关键写入不 await，打印堆栈后忽略（.catch(e => console.error(e))）；非热路径（定时任务/管理后台/后台任务）必须 await、禁止 fire-and-forget——关键业务错误向调用方传播不得吞，非关键补充记录（审计日志等）catch 打印堆栈后继续；事件回调/Interval 里的异步调用必须 .catch(e => console.error(e)) 防 unhandled rejection
- 防御性代码只加在系统边界（用户输入、外部 API 响应、DB JSON 列、Redis 反序列化），内部数据流信任不防御
- Redis/DB 默认不会失败，不写补偿/重试/降级
- 一切对外网络调用必须显式超时：统一封装给默认超时，禁止无超时的 fetch/连接/查询——漏一个就可能拖垮连接池

## 数据与金额

- 数据库只用最简单的数据类型，不搞数据库关系，用程序关联
- 金额存 DECIMAL、程序内一律 Decimal 库运算，禁止 float 算钱；float 仅允许出现在 Redis 累加计数，且对阈值判定必走 epsilon（「三级缓存架构」浮点条是本条的特例）
- 撤销必须与正向严格对称：正向动了哪个量，反向就只反向那一个，别既补偿一处又回滚另一处（两处等价时 = 重复撤销）。典型「基数 + 已用」记账（剩余 = 基数 − 已用）撤销一笔消费只能二选一：补基数 或 回拨已用，同时做则剩余净增（曾因此被刷余额）
- 支付回调/外部 webhook 必须幂等：按唯一键（订单号/通知 ID）去重，重复通知不得重复入账/重复发货

## 时区

- 服务器/进程/存储恒 UTC；业务时区收口单一变量（项目须提供前后端各一处配置点，默认北京时间 Asia/Shanghai，改这一个变量即全局切换），凡业务时区一律读该变量，禁止散落硬编码时区名或写死偏移（UTC+8/+08:00/28800）。DB 存 UTC、SQL 用 UTC_TIMESTAMP()、前端按业务时区显示；前端提交的业务时区时间由后端统一转换函数转 UTC 存储（项目须提供）
- 区分「绝对时刻」与「业务日界」（混用是时区 bug 反复发作的根因）：绝对时刻（createTime/请求时间/到期时间）UTC 存、只在显示边界转业务时区；两时刻求差与时区无关，不为 diff 转时区。业务日界（"今日/本月"归属、日限额/配额重置、按日聚合的 Redis key/分区、日期筛选）一律按业务时区算，禁止 UTC 日（toISOString().slice(0,10)）或进程本地（setHours(0,0,0,0)）判"今天"
- 日界读写对称 + 跨端一致：同一日界（尤其按日聚合的 Redis key/计数）读写口径必须一致否则记账错位，多后端共存各端同步
- 按业务日分桶在 app 端算：MySQL 禁用 CONVERT_TZ/时区表（命名区未装静默返 NULL），取原始行（时刻+金额）在程序里归桶；ClickHouse 自带时区库用 toTimeZone(业务时区)。少数固定 +8 是协议/上游语义非业务时区（如支付网关时间戳须 GMT+8、上游 key"次日重置"近似），带 [人工决策] 注释保留，切业务时区不动，审查勿当残留"修正"
- 时区存 IANA 名不存偏移（偏移随 DST 变，存名才能还原历史/未来时刻）；接口传时间用 ISO 8601 带时区（...Z/+08:00），禁止裸 naive 字符串（2026-06-27 10:00:00）跨系统传
- 多业务时区产品：日界按该用户/租户的时区算；单时区产品退化为一个全局变量，但日界仍走业务时区不走 UTC/进程本地
- 定时任务：时区感知调度器显式指定 timezone，禁止隐式跟服务器本地或写死偏移；"用户本地某时刻"任务把「本地时间+业务时区」换算成下次 UTC 触发时刻入队（或周期扫描匹配），避开 DST 切换窗口（凌晨 1–3 点）排任务；多端同一 cron 仍抢分布式锁全局只执行一次

# 三、分布式与缓存（适用 MySQL + Redis + ClickHouse 存储栈）

## 新增/修改功能时的思考维度

不是每个功能都需要分布式锁/熔断，但必须想过再决定不需要——"不需要"是决策，"没想到"不是：
- 状态放进程内存还是 Redis？多实例同时改会怎样？
- 重复执行有副作用吗？要幂等吗？
- 依赖挂了怎么降级？直接报错还是兜底？
- 新旧版本共存数据格式兼容吗？Redis key 结构变了其他后端能读吗？
- 超时怎么设？会不会一个慢请求拖垮连接池？

## 数据权威性

- MySQL 是唯一权威数据源（配置/用户/计费/累计统计）；禁止外键/ORM 关系映射，只用最简单的数据类型，表间关联全靠代码
- Redis 随时可丢：缓存层丢了从 MySQL 重建，不可作为持久化依赖；运行态（并发计数/RPM/会话，Redis 即权威）丢了从零自愈。判断标准：Redis 没了能从 DB 重建吗？能 → 缓存；不能 → 运行态
- ClickHouse 随时可丢：只做异步分析写入与报表，不参与业务决策；业务关键数据必落 MySQL，禁止业务逻辑依赖 CH 查询结果

## 三级缓存架构

请求 → L1 进程内存(~0ns,每实例一份) → L2 Redis(~1ms,全局共享) → L3 MySQL/ClickHouse(~5-50ms,持久化)

- L1 放高频读、低频写、容忍短暂不一致的数据（配置/路由表/定价表）；跨实例强一致状态（并发计数/配额余额）走 L2；L1 不做原子操作。条目会增长的 L1 用 LRU（max+ttl），静态映射用 Map
- 失效广播：Redis Pub/Sub 结构化消息（entity/action/id/patches），按事件语义精细处理（reload/patch/remove/disable），禁止盲刷全量（会读回未持久化的旧状态）；Pub/Sub 丢失靠 TTL 过期自然修复（最终一致）
- Redis 读-改-写必须原子（并发竞争与部署模式无关）：先 GET 再 SET 并发必出 bug，用 Lua 或 MULTI+EXEC
- 浮点累加值对精确阈值禁止裸比较：INCRBYFLOAT/HINCRBYFLOAT 累加读回与精确基数（MySQL DECIMAL/业务阈值）比较残留 ~1e-13 误差，裸 >0/>=/== 边界必误判（耗尽判成有余而误放行）。凡「浮点累加计数（余额已用/RPM/并发/配额）对阈值」判定一律 epsilon 容差，阈值对齐业务最小精度（DECIMAL(16,6) 取 1e-6）；同一判定多端口径必须统一（NestJS new Decimal(Redis字符串) 原样保留残差必中招，Go 经 float64 中转一般收敛）。判例见项目代码 [人工决策] 注释
- Redis 禁止无界大 key：单 value、单 Hash/Set/ZSet 的体积与条目数要有上界，会随数据增长的按业务键分片；LRU 管住 L1 条目数，这条管住 L2 单 key 增长

## 循环内 I/O 批量化（禁止 N+1 串行往返）

- 禁止在循环里逐条 await Redis/DB/Lua。判断三连：集合随数据增长 + 每轮一次网络往返 + 可合并 → 必须批量；按真实数据量校准（十几条不值得批，上千条必须批——曾有项目因启动逐条 seed/readback 数千个 key 卡约 10 秒）。新增「遍历实体读写」的循环前先自问「能 pipeline / CASE WHEN / 批 INSERT 吗」
- 修法：Redis 多 key 读写 → 单次 pipeline()，大集合按 ~200–1000 分片；SQL 逐行 UPDATE → SET col = CASE id WHEN.. THEN.. END ... WHERE id IN(...) 单条；逐行 INSERT/DELETE 见「批量写入规范」；循环内查询去重 → 循环外预载 Map/Set 消 O(N²)，复合键含可变文本用 \u0000 转义作分隔符（勿写裸 NUL 字节，会破坏 grep/git diff）；Lua → pipeline evalsha（不改单条原子性，NOSCRIPT 兜底退单条 EVAL）
- pipeline 错误必须逐项检查（命令错误降级到 result[i][0] 不再自动抛）：计费/配额/状态重建的读 fail-fast 上抛（项目须提供 execOrThrow 式封装），绝不吞成 null/跳过致少算（曾因吞错少回放计费增量致剩余虚高、误放行）；非计费运行态/统计读保留「记日志后跳过」；批量写整批失败降级逐条定位
- 不算违规：已分片的批量循环、N 小且固定、对外 API 限速逐调、逐条抢分布式锁、强顺序依赖
- 同一逻辑各语言端都要批量（Go go-redis Pipeline、GORM CASE WHEN/批量 INSERT）

# 四、代码规范

## JS/TS 通用

- 变量完整拼写：groupId/channelId/channelKeyId，禁止 gid/cid/ckid；迭代变量用集合名单数（for (const row of rows)）禁单字母；作用域越大名字越完整，单行 lambda 参数可短名；修旧代码顺手改缩写
- 文件名小写，用 _ 连接
- 定义方法用 const 不用 function
- 注释都用单行注释
- 函数能一行返回就一行返回
- 禁止过度封装：一次性逻辑直接内联
- 禁止 || 加默认值（除非是外部输入/API），内部配置缺失应直接报错
- 禁止 (xxx as any).prop = value 绕过类型检查
- API 函数必须以 Api 结尾：getXxxApi、createXxxApi、updateXxxApi、deleteXxxApi
- 库导入放顶部，项目内导入放下面，中间空一行
- 第三方基础库（时间/精度等）统一放在 lib 入口文件导出，业务代码从 lib 取；具体选型由项目规定
- 项目内导入超 3 项用命名空间导入：import * as dtos from './upstream_account.dto'，引用处 dtos.CreateXxxDto（npm 库不适用）。两个例外保持命名导入：被本文件 export {} re-export 的桥接、Vue 组件在模板作标签。禁止以"导入列表长"为由拆分被导入的文件，导入写法问题用命名空间导入解决
- 导出风格 inline：本地符号在定义处直接 export，禁止文件尾聚合 export { a, b, c }；唯一例外是 lib 入口 re-export 第三方库（export { X } from 'pkg'）
- 环境变量单一入口：process.env/import.meta.env 只在单一配置模块读取并导出 env 对象，业务代码一律从 env 取值，禁止散落 process.env.X（及其 || 默认）；含 OS 环境（HOME/USERPROFILE/APPDATA/XDG_*）与 worker 身份（NODE_APP_INSTANCE/WORKER_COUNT/pm_id/NODE_ENV），派生量从 env 再算；新增配置加 env 模块并按需 fail-fast。后端仅两类例外可直接 process.env：① dotenv 启动引导（早于配置模块）② 子进程环境按白名单动态枚举拷贝；process.pid 是进程 API 不受约束

## NestJS（适用 NestJS + TypeORM + MySQL 技术栈）

### 导入规范

- 项目内导入用 src/ 前缀；同目录用 ./，同模块一两层 ../ 可用，超两层改 src/（修旧代码顺手改）
- 搬迁代码直接更新 import 路径，禁止留 re-export 桩
- 外部依赖库放顶部，项目内导入放下面，中间空一行；空行下按 src/ 绝对路径在前、相对路径在后，不再插空行，段内顺序不强制

### 控制器与 DTO

- 控制器薄壳：只做 DTO 校验 + 调 Service；查询参数用 DTO 定义（默认值/类型转换/枚举校验用装饰器）
- DTO 装饰器横向写：@ApiProperty({ description: 'xxx' }) @IsString() field: string
- 模块 DTO 集中放单个 *.dto.ts，不按子域拆分，文件大不是拆分理由

### Entity 与 DB

- @Entity() 必须继承项目统一 BaseEntity（日志表除外）
- 禁止 repo.save(plainObject)——时间由代码显式控制：INSERT 设 createTime/updateTime: new Date()，UPDATE 设 updateTime: new Date()
- 启动时禁止执行 CREATE TABLE/ALTER TABLE 等 DDL，表结构由人工管理

### 日志规范

- console.error(e) 是追加不是替换：原有带业务上下文的 this.logger.warn/error(...) 保留在其后；原本没 logger 的只加 console.error(e)
- 对外 HTTP 必须走统一封装记录，禁止裸 fetch()（项目须提供统一 HTTP 封装）

### Redis Key 管理

- 所有 key 集中注册在 Schema Registry（构造函数 + TTL + 容量限制），禁止 service 里硬编码 key 字符串；Hash field 完整拼写（usedQuota 非 uq）camelCase，TTL 在 *RedisKeyTTL 常量管理
- 禁止 Redis KEYS 命令，用 dbsize()/scan() 替代

### 批量写入规范

- 禁止循环逐条 INSERT/DELETE：批量 INSERT 超 1000 条按 1000 分片（防超 max_allowed_packet），删除用 WHERE id IN (...) 一条 SQL
- 批量去重用 orIgnore()/ON DUPLICATE KEY，不用循环 try-catch 捕获 1062
- 整批失败降级逐条重试定位（InnoDB 单条 INSERT 原子，不会部分插入）

### 开发与调试

- NestJS dev 用 npm run dev，勿用 bun run dev（bun 作父进程时 Windows 下 Ctrl+C 关停日志按 GBK 乱码；bun 只跑应用本体没问题）；链路 = 包装脚本显式用 node 跑 → swc 编译 → --exec bun 跑应用；swc 不做类型检查，交给 IDE
- swagger 不用 CLI 插件（swc 不支持其编译期 transformer），DTO 文档手写 @ApiProperty

## 前端

### 通用（Vue 技术栈）

- css 用原子化工具类（tailwind 语法系），具体引擎（tailwind/UnoCSS 等）由项目规定
- 时间统一格式化为 YYYY-MM-DD HH:mm:ss，时间库由项目规定（经 lib 入口导出）
- 包管理器由项目 CLAUDE.md 规定
- 文字最小 14px
- 注意现有代码风格，新代码简单粗暴
- 交互优先级：能点击就不让输入；必须输入时做「可选项 + 允许输入」（select + allow-create），不做纯手敲；常用值、枚举、固定选项一律给成可点选的 option
- http_api 调用有封装不会 reject，不用 try-catch
- 导入分组：外部库顶部（@scope/pkg 如 element-plus 算外部），项目内（@/、./、../）在下、中间空一行，@/ 在前相对在后，段内不强制；.vue 只规范 <script> 块
- 导入路径写全后缀：项目内导入一律写到真实文件——目录补 /index.vue 或 /index.js，单文件补 .vue/.js/.ts（TS 不认 .vue 省略解析，会报 Cannot find module）

### Element Plus（适用 Element Plus 技术栈）

- prop 类型严格匹配：el-input-number 只接受 Number|Null，后端字符串在加载/保存边界转换、转字符串前用 Number.isFinite() 防 "NaN" 写回；el-switch(Boolean)/el-select(匹配 option 值类型)/el-slider(Number) 同理
- 禁用 Element Plus 2.x→3.0 废弃 API（老→新）：group 内 el-radio/el-checkbox 选项值 label→value 且不绑 nil——"全部/不限"档用 value="" 等哨兵、提交时再转回 undefined（:value="undefined" 照样告警；单独 el-checkbox 用 label 作显示文本不告警）；true-label/false-label→true-value/false-value；el-link :underline="false"→underline="never"；el-pagination small→size="small"；el-button type="text"→type="link"；el-dialog/el-drawer #title slot→#header（title prop 不废弃，el-alert/el-menu/el-sub-menu 的 title slot 也不受影响，勿误改）；v-infinite-scroll 指令→el-scrollbar

### Pinia Store

- 按功能分区，用 // ========== xxx ========== 分隔
- 每个分区：数据 ref 在前，方法紧跟其后
- 导出时拍平，用注释分组
- 调用：store.tags / store.fetchTags() / store.getTagName(id)

# 五、环境与流程

- 多个 Claude Code 窗口并行改不同模块，改完不要跑编译/构建（会冲突）；禁止自行运行 tsc/npm run build/pnpm build 等编译构建命令，除非用户明确要求
- WSL 文件权限：写入/新增/移动文件后统一 chmod -R 777 <改动路径>（NTFS 多实例+Windows 工具混访权限会漂移，只统一最开放值；不用 666/755）
- Git：只读查询可用（git status/git log/git diff 等）；禁止所有写操作（git add/commit/push/checkout/restore/reset/clean/stash/rebase/merge 等），由用户自行执行；修复文件用 Edit/Write 工具

"Implement the simplest solution that works. Follow KISS and YAGNI strictly. No over-engineering, no speculative features, no unnecessary defensive code, error handling, validation, or boilerplate unless explicitly required."

（KISS 以满足「性能与规模」为前提：百万级规模下的性能能力是需求本身，不算 over-engineering）
