# 版本: <261023.0>

tests/ 是 qadmin 多语言同构后端的跨端 API 健壮性 + 返回格式一致性测试目录。
本文件只放本目录的约定/原则/铁律；"怎么跑、目录结构、断言口径表"等操作内容见同目录 README.md，单文件实现细节看文件头注释，不在此重抄。

## 使命

对所有不需要外部 key 的 API，做到两件事：

1. 单后端：每个端点「能用 + 返回结构正确」，并覆盖黑白盒负向健壮性
2. 跨后端：NestJS / Go / Rust 同一端点的返回格式一致（成功结构一致 + 错误契约一致）

"不需要外部 key" 是硬边界，见下「铁律 2」。

## 心智模型（动手前先装进脑子）

- 多语言同构后端共享一套基础设施：NestJS(server/ :3000 /api)、Go(server_go/ :9721 /api-go)、Rust(server_rust/ :9811 /api-rust) 共用同一 MySQL(qadmin_dev) + 同一 Redis + 同一 ClickHouse。语言只是实现不同，对外契约应一致——这正是要测的。
- NestJS 是唯一真值源：契约以 NestJS 为准。后端缺写接口返回 404/501 → lifecycle 判失败暴露同构缺口（8 后端均承诺对齐 NestJS、可运行，不再静默 skip）；compare 出现 status_mismatch/insufficient 是要发现的同构差异，不是 harness 的 bug。
- 三个数据源角色：MySQL 权威；Redis 运行态（登录态/缓存/在线/计数）；ClickHouse 弱依赖、仅分析。

## 铁律

### 1. 运行环境（Windows + bun）
本环境是 Windows：用 Windows bun 运行测试（bun run test:go/bun run test:rust/bun run test:nestjs/bun run test:compare）。tests 属前端栈，依赖使用 Windows pnpm 管理；Agent 可从 WSL 调用 Windows 工具完成任务所需的安装和测试，无需逐项确认，不用 Linux 工具重装 Windows 依赖。

执行前核对 package.json 实际脚本、目标服务与数据库；包含 seed、flush:redis 或共享数据清理的入口仍须符合专项授权，不能把此类操作视为纯只读对拍。保留下文的测试数据隔离、串行执行与外部 key 边界。

proxy_pool runtime 测试须知：biz.proxy_pool.runtime lifecycle 的第一个步骤 boot_local_proxy_env 会用 lib/local_proxy_env.ts 在 Node 进程内起本地 socks5+HTTP 服务（无需外部进程）。但 stress_test_start 步骤会对被测后端发大量请求，可能导致 ECONNRESET 中断后续 suite——这是测试稳定性问题（重跑可消除），不是后端 bug。

### 2. 外部 key 边界（本目录的立身之本）
- 禁止任何测试依赖真实外部凭据（短信网关、SMTP、OAuth、真实代理等）。
- 需要外部端点的功能二选一：① 起本地替身（如 lib/local_proxy_env.ts 起本地 socks5/http 服务供 proxy_pool 用）；② 只测配置/管理层（mail/sms/social 的 CRUD），真发送步骤显式 skip。
- 加新模块先问：它要外部 key 吗？要 → 走上面两条；不要 → 正常全覆盖。

### 3. 测试数据隔离（前缀只隔离新建行，不解决共享单例）
- 测试写数据必须走 lib/test_data.ts 的 TEST_PREFIX（按端命名空间 qa_test_<后端>_，由 .env.* 的 BACKEND 决定）。禁止硬编码 qa_test_ 字面量。
- 前缀只隔离「新建的 qa_test_ 行」。改共享单例的步骤（admin 资料/偏好、种子行、全局缓存、在线会话）前缀管不了——含这类步骤的套件必须单后端跑（见执行模型）。
- 唯一字段注意长度：sys_user.user_name / role_name 是 varchar(30)，前缀已占 13-15 字符，构造用户名/角色名时后缀取短的。
- 各端自清理用 TEST_PREFIX 只删自己数据；全局兜底可 LIKE 'qa_test_%' 一把扫。

### 4. 写/动作/破坏性套件必须单后端串行
共享单例三端并发跑会互相覆盖（确定性冲突，不是偶发 flake）：04_destructive 清全局 Redis/登录态；02_lifecycle/system_actions 改 admin 自己的资料/偏好、种子 job、qadmin:sys:dict 缓存类目、全站消息已读。故写/动作/破坏性套件只能单后端、同一时间只跑一端（单端命令含 01-04 全套）。唯一可三端并发的是只读 test:compare。
全局红线：别的窗口/会话正在跑测试时不要再起测试（共享 MySQL/Redis），等它跑完。

### 5. 断言四态 + 跨语言只比结构
- 四态详见 README「断言口径」：success / unauthorized(HTTP200+code401) / validation(HTTP400) / bizError(HTTP200+code非200)。
- 跨端成功响应只比「字段存在性 + 值类型」，不比标量值（时间/数字序列化跨语言噪音大）。
- 跨端错误响应比 HTTP状态码 + body.code + errCode（i18n 跨后端契约，三者逐字一致），不比 msg（按语言本地化）。

### 6. 防假绿
- coverage_gate：整组 active 端点一个都没验证到（后端没起/库空）→ 红灯。
- 带 :param 的端点必须在 lib/fixtures.ts 的 LIST_SOURCES 注册取真实 id；解析不到 → 显式 skip，不静默放过。
- 请求必带 User-Agent + tenant-id 头（登录解析 UA，不带会 500；多租户登录要 tenant-id）。http_client 已默认带。

### 7. ClickHouse 弱依赖
业务断言禁止依赖 CH 查询结果。若测 CH 摄入，按「尽力 + 最终一致 + 可用性门控（CH 不可用则 skip）」，CH 挂了不能让测试红。

## 并行多后端执行模型（本目录的核心能力）

唯一能三端并发的是只读对比 test:compare；写/动作/破坏性套件必须单后端、同一时间只跑一端。
原因：三端共享同一 MySQL + Redis + 同一个 admin 账号 + 同一份种子。写套件里大量步骤改的是共享单例——admin 自己的资料/分页偏好、种子行(如 jobId=1)、全局配置/字典缓存、qadmin:sys:dict 缓存类目、在线会话/登录态。按端前缀只隔离「新建的 qa_test_ 行」，隔离不了这些共享单例，三端并发跑必然互相覆盖（确定性冲突，不是偶发 flake）。

- test:compare：三端只读端点(含 biz，仅 GET)对比返回格式 + 负向错误契约一致性。三端并发：是（只读，安全）
- test:nestjs / test:go / test:rust：单后端全套(契约+CRUD+04 破坏性)深测。三端并发：否（同一时间只跑一端）

- 要"同时打三端 + 对比返回格式" → test:compare（这就是"同时启动多端再对比"的正解）
- 要"把某个端测穿(含破坏性自愈)" → 单端命令，且同一时间只跑一个后端
- 按端前缀(qa_test_<后端>_)的作用：残留数据可归因到具体后端 + 纯数据 CRUD 步骤若选择性并发也不撞唯一键；它不能让整个写套件并发安全（共享单例步骤照冲）。

前提：先在仓库根 npm run setup 起 MySQL+Redis+ClickHouse 并灌种子，再起要测的后端（NestJS npm run dev / Go go run ./cmd/server / Rust just run）。

## 加覆盖的工作流（指针，不重抄实现）

1. 只读 + 负向契约：写 contracts/base|biz/*.contract.ts（参考 post.contract.ts），负向端点填 expect。
2. 写操作闭环：写 contracts/lifecycle/*.lifecycle.ts（参考 post.lifecycle.ts），数据用 TEST_PREFIX，cleanup 兜底。
3. 注册到 contracts/registry.ts：往 BASE_CONTRACTS / BIZ_CONTRACTS 加一项 → 单后端 cases 与三端 compare 自动都覆盖（lifecycle 另在 cases/02_lifecycle/crud.test.ts 注册，破坏性在 04_destructive）。
4. 带 :param 的端点：在 lib/fixtures.ts 的 LIST_SOURCES / PARAM_LIST_SOURCES 注册对应 list 接口。

## 黑白盒健壮性矩阵（"覆盖所有黑白盒"的展开方向）

负向不止当前四态。加端点时按这张矩阵想一遍该补什么——白盒=读各端 DTO/validator/路由拿精确约束去打边界；黑盒=不看实现从外部打：

- 鉴权/越权：无 token / 畸形 token / 过期 token / 低权角色访问高权端点 / 跨租户访问他人数据 / 越级提权
- 输入边界：空 / 超长(maxLen+1) / 负数 / 0 / 超大数 / unicode·emoji·null 字节 / 类型混淆(string↔number↔array↔object)
- 注入：过滤参数里的 SQL 片段 / 存储字段里的 XSS / :param·文件路径的路径穿越
- 协议：错误 HTTP method / 缺失·异常 Content-Type / 畸形 JSON / 多余未知字段 / 重复 query key
- 分页：pageNum=0/-1、pageSize=0/超大/非数字
- 幂等并发：重复删 / 重复建 / 删后改 / 并发写同一资源

这是方向不是一次写完。新端点至少覆盖「鉴权 + 一个输入边界」，逐步往全矩阵推；跨端一致性要把负向也纳入（同一非法输入，三端错误契约应一致）。

## 覆盖审计

- 现状（灰盒）：pnpm test:coverage-audit 跑 compare/api_coverage_audit.ts，比对前端 API 入口与测试请求面，直接看脚本输出（不固化快照文件，避免 drift）。
- 进阶（白盒）：枚举各后端实际注册路由（NestJS RouterExplorer / gin routes / axum router）反向 diff，抓「前端没调但后端有」「NestJS 有但 Go/Rust 缺」的端点——发现同构缺口的更强口径。
