# 通用工程规则

本文件定义项目内自包含的跨语言默认规范；存储栈与框架章节仅在采用该技术时适用。项目具体约束见 `CLAUDE.md` 及其目录引用，业务决策见 `DEC.md`。

## 基本约定与人工决策

- 默认中文回复，开头称呼 ssx，直说结果与理由；规则文件及引用默认人工维护，仅在用户明确要求时编辑。
- 指导文件采用简单纯文字（标题、列表），每条新写摘要不超过 150 字，详细事故经过留代码注释或模块资料。
- 仅用户实际确认的决策才在相关代码标注 `[人工决策-yyyy-MM-dd HH:mm:ss]`（北京时间到秒）；修改前核对是否仍有效，未由用户决定的技术修复用普通注释，不冒充人工决策。通用 Skills 不能覆盖项目约束或扩大权限。

## 性能、复用与分层

- 按实际数据上界、增长趋势和性能预算设计，增长型数据须有界查询、分页、分片或流式处理，禁止无条件全表扫描或将增长型数据全量载入内存；WHERE/ORDER BY 对齐索引（拿不准 EXPLAIN），列表必带 LIMIT，深分页用 id/时间游标；大表统计走分析库或预聚合表；只增不删的日志/流水/快照建表即定义 TTL/分区/归档。
- 复用四级阶梯：① 项目既有封装 → ② 已装依赖 → ③ 成熟持续维护开源库 → ④ 均不满足才手写并说明原因；同一语义全项目只留单一实现，热路径引库先评估开销。
- 沿用现有模块边界与单向依赖，禁止循环依赖（反向能力用回调/接口注入）；Controller/Handler 薄壳，业务放 Service 或纯函数，上层做路由分发、下层做领域闭环，不为“清洁架构”增加空壳层。

## 最简实现与禁止过度防御

- 默认信任内部调用契约、类型系统、框架保证及已完成的上游校验，同一数据同一约束只校验一次。
- 新增防御、兼容、兜底及异常处理必须有明确的触发路径或业务契约依据，禁止以“以防万一”“未来可能”为由添加。
- 禁止无依据的判空、类型转换、默认值、重复校验、异常吞噬和静默降级。内部契约被破坏时应暴露错误并修复源头。
- 不为假想需求预留扩展点、配置项、兼容层或抽象层。
- 保留必要的系统边界校验、安全、权限、并发、幂等、数据一致性及明确约定的业务容错。
- 每次实现完成后，主动检查本次 Diff，删除所有没有实际必要性的防御分支、兜底、抽象和冗余代码，在保持业务正确性的前提下交付最简实现。

## 日志、边界与数据金额

- 错误日志必须打印完整堆栈与业务上下文（Nest 原有 `this.logger.warn/error` 保留并追加 `console.error(e)`），禁止只打 message 或静默吞错；关键节点留 `[模块名] key=value` debug 日志；同一签名告警按时间窗口折叠并掩掉易变段保证桶数有界。
- 热路径非关键写入可不 await 但必 catch 打堆栈；非热路径（定时任务/后台）必须 await，关键错误上抛，事件/Interval 异步调用必防 unhandled rejection。
- 防御代码只放在系统边界（用户输入、外部 API、DB JSON、Redis 反序列化结果）。Redis/DB 按可靠基础设施处理，不写无依据补偿/降级；一切对外网络调用必须显式超时并走统一封装。
- 客户端往返计时含事件 loop 排队，埋点与阻塞重活分 tick，认定对端慢前核对端慢日志；小批量只看总耗时绝对阈值，大批量再看单条均值。
- 数据库只用简单类型，禁外键/ORM 关系映射，靠代码关联；金额存 DECIMAL、程序内一律 Decimal 运算（禁 float 算钱）；正向与撤销记账严格对称（“基数 + 已用”模型撤销消费只动一侧，禁双向重复补偿）；支付回调/webhook 按唯一键幂等去重。

## 时区、分布式缓存与批量 I/O

- 服务器/进程/存储恒 UTC（SQL 用 `UTC_TIMESTAMP()`，跨系统传带时区 ISO 8601）；业务时区在前后端各一处配置（默认 `Asia/Shanghai`，存 IANA 名不写死偏移）。绝对时刻只在显示/输入边界转换、求差不转时区；“今日/本月”、日配额重置、按日 Redis key/分区和日期筛选统一按业务时区算（MySQL 禁 `CONVERT_TZ` 在应用端归桶，CH 用 `toTimeZone`；协议固定 +8 带 `[人工决策]` 保留）；定时任务显式设 timezone、避开凌晨 1–3 点 DST 窗口并抢分布式锁保证全局一次。
- MySQL 为配置/用户/计费权威源；Redis 缓存可从 MySQL 重建，仅明确允许丢失的状态归运行态从零自愈；ClickHouse 只做异步分析报表，不参与业务决策。
- 三级缓存：L1 放高频读低频写数据（增长型用 LRU `max+ttl`，静态用 Map），跨实例强一致状态走 L2 Redis；失效广播用结构化 `entity/action/id/patches` 精细处理，禁盲刷全量；Redis 读改写用原子命令、Lua 或 `WATCH+MULTI/EXEC`；Redis 浮点累加对精确阈值必走统一 `epsilon` 容差（整数计数不加容差）；禁无界大 key 与 `KEYS` 命令（用 `SCAN`/`DBSIZE`）。
- 禁止增长型循环 N+1 串行往返：Redis 用 pipeline（200–1000 分片，Lua `evalsha` 遇 `NOSCRIPT` 回 `EVAL`），SQL 用 `CASE WHEN` / 按 1000 分片批量 `INSERT`（`orIgnore`/`ON DUPLICATE KEY`）与 `WHERE id IN (...)`，循环外预载 Map/Set（复合键用 `\u0000` 转义）；pipeline 逐项查错，计费/配额/状态重建读失败上抛，超时或结果未知禁盲重试。

## JS/TS、NestJS 与前端通用细则

- JS/TS：变量完整拼写、迭代变量用单数，文件名小写 `_` 连接，函数用 `const`、单行注释；禁内部配置用 `||` 静默兜底、禁 `(x as any).prop` 绕类型；API 函数以 `Api` 结尾；外部库导入在顶、空行后项目内导入（绝对路径先于相对路径），项目内导入超 3 项用 `import * as`（Vue 模板组件例外），本地符号定义处 inline `export`（`lib` 转导出第三方库例外）；环境变量只在单一 `env` 模块读取（仅 dotenv 引导与子进程白名单枚举例外）。
- NestJS：项目内导入超两层用 `src/`，搬迁不留 re-export 桩；Controller 只做 DTO 校验与调 Service，DTO 装饰器横向写并集中放单个 `*.dto.ts`，手写 `@ApiProperty`（不用 swagger CLI 插件）；Entity 继承 `BaseEntity`（日志表除外），显式设 `createTime`/`updateTime` 禁 `repo.save(plainObject)`，启动禁自行跑 DDL；dev 用 `npm run dev`（node 包装 → swc → bun）。
- Vue 与 Element Plus：原子化工具类优先，时间统一 `YYYY-MM-DD HH:mm:ss`（经 `lib` 导出），默认文字最小 14px（后台密集表格豁免以项目规则为准），能点选不手输（可选项 + allow-create），项目内导入写全真实文件后缀（`.vue`/`.js`/`.ts`）；Pinia 用注释分区，每区 ref 在前、方法紧随、拍平导出。Element Plus 严格匹配 prop 类型（`Number.isFinite` 防 `"NaN"`），禁用废弃 API（group 内 `label`→`value` 且不绑 nil、`true-label`→`true-value`、`:underline="false"`→`underline="never"`、`pagination small`→`size="small"`、`type="text"`→link、`dialog/drawer #title`→`#header`、`v-infinite-scroll`→`el-scrollbar`）。
- 表格与树形组件优先完整显示单元格及展开后各级节点文字，不无故省略截断（单列自动测宽设像素上限防超长长文失控）；表格外框按各列真实内容总宽紧凑收敛，严禁默认或无故用 fit 或 100% 宽度将窄中表格强拉满屏，仅真实内容总宽超出视口时才在表内横滚。

## 环境与操作边界

- 各语言本地开发验证均使用 Windows 宿主机原生工具链、锁文件与缓存（缺少工具可在 Windows 宿主补齐；核对 `process.platform=win32`、`GOHOSTOS=windows`），严禁在 WSL/容器/虚拟机另装开发工具链或覆盖 Windows 依赖目录。
- 主任务、子代理及后台任务从 WSL 非交互调用 Windows 程序时优先用非 PTY 通道。仅在无需 stdin 且未提供输入时，在 Bash/Zsh 命令开头加 `< /dev/null`，确认重定向作用于首个 Windows 进程。保留管道、文件重定向和 here-document 输入。
- PowerShell 加 `-NoProfile -NonInteractive`。多行或嵌套脚本优先用独立文件，通过 `-File` 传入 Windows 可读路径，用完清理本次临时脚本。禁止在 Bash/Zsh 命令中直接嵌套 PowerShell here-string。启动卡住或只收到 `ESC[6n` 时先查 PTY、引号和 stdin，避免原样重试。
- 测试、构建、类型检查与脚本验证须单次退出并设置覆盖依赖下载、编译、链接、测试与收尾的整条命令总超时（`go test -timeout`、`vitest run` 不替代总超时，禁未获准留驻 watch/dev）；执行器须在总超时或取消时回收 Windows 子进程树（优先用 Windows Job Object 托管入口，WSL `timeout` 不替代 Windows 侧回收）。
- 主任务跟踪后台任务至退出。超时、中断、取消或交付前，不能只停 Linux 包装进程。按 PID 和父子链回收本任务残留的 Windows 子进程树，核验退出并清理 `%LOCALAPPDATA%\Temp` 中本任务中断遗留的 `go-build*` 目录。严禁按进程名盲杀，保留用户既有终端、常驻服务和浏览器。
- 另查 `wsl.exe` 直接创建、可能在 Job 外的 `conhost.exe --headless`。仅当 PID、创建时间和调用链能确认它属于本任务，且该终端已无活跃工作进程时才回收。不得仅凭父进程相同或 CPU 占用高就终止。
- 手工编辑用 Edit/apply_patch，保持行尾与 `777` 修改路径权限（禁递归 `chmod/chown`）；Git 仅允许只读查询，写操作由用户执行；数据库重建、共享数据清理与生产写/重启/部署均须当次明确授权。
