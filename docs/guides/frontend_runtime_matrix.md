# 前端性能监控原生运行时验证矩阵

本矩阵记录当前同步任务的真实隔离验证，不以一种语言的结果代替另一种语言。生产未部署；fixture 仅替换登录身份，实际权限、平台租户限制、接收器、原生数据库客户端、聚合与告警代码保留。

运行入口（Windows Node，通过统一 Job Object 托管）：

```powershell
node D:/code/ssx/llysc/server_data/dev_tools/browser/run.mjs --cwd D:/code/ssx/qadmin --timeout-ms 1200000 -- tests/scripts/frontend_observability_integration.mjs --runtimes go,python --runtime-config tests/fixtures/frontend_observability/runtimes.json
```

每轮创建唯一 UUID 后缀的独立 MySQL 8、Redis、ClickHouse 容器与随机 loopback 端口。默认矩阵为 Go/Nest/Rust；`--runtimes` 选择新增原生端与 Go 真值端对拍。`runtimes.json` 是本机验证工具路径，不是产品部署配置。Swift 根据本次明确授权使用隔离 Linux Swift 镜像和只读产物卷；其他运行时用 Windows 原生工具链。

每份 `result.json` 保留所选运行时、源码运行前后 SHA256、端口、容器镜像身份、测试项和清理结果。`sourceStable=true` 只证明该轮测试源码未变化；后续改动应参考更新一轮结果。所有列表 SQL 在数据库全结果上排序后分页，所有分析查询采用去重样本，额外慢诊断不作为分位数/失败率分母。

## 最终矩阵

12 个运行时均通过各自真实 HTTP/存储矩阵，累计 210 项分组检查执行。每个运行时都有仅它开启后台任务、Go 真值端不启动后台任务的自动聚合证据；Go 本身也单独验证。机器可读汇总为 `.agent_tmp/20261102_frontend_db/final_matrix.json`，汇总脚本重新检查了每份报告、产品源码当前 SHA256、容器停止状态和 Job Object 零残留。

最终能力对拍发现 Go 少两个向后兼容元数据字段 `rawMaxHours=720`、`source=hourly_baseline`，已补充并在 C/C++ 最后完整矩阵实测。早期成功报告的 Go 引用源码 hash 因此不同；汇总脚本验证差异恰好仅这两个常量，并明确记为后续验证，未声称这些旧报告测试过新源码。其他运行时产品代码与其最终证据保持一致。

| 运行时 | 原生环境 | 当前证据 |
| --- | --- | --- |
| Go | Windows Go 1.26.1 | 18 项通过，单独真实 Start 自动维护及最新能力元数据，`frontend_fixture_1793617365962_9fdc7e70` |
| NestJS | Windows Node 24.22.1 | 17 项通过，仅 Nest 开启原生模块后台维护，`frontend_fixture_1793616058608_3c37c96b` |
| Rust | Windows rustc 1.95.0 | 17 项通过，仅 Rust 开启原生 Tokio 维护，`frontend_fixture_1793616058417_2cffdb5d` |
| Python | Windows Python 3.12.10 | 17 项通过含原生启动后台任务、nullable wire 和 producer 配置持久化，`frontend_fixture_1793616556899_a22a7bef` |
| C# | Windows .NET SDK 10.0.403 | 17 项通过含独立 HostedService 自动维护、canonical 实际持久化和 nullable wire，`frontend_fixture_1793616137095_92eaa420` |
| Java | Windows JDK 21.0.8 | 17 项通过含独立原生 MyBatis 调度、原始浮点策略持久化后 Go 读取和 nullable wire，`frontend_fixture_1793616318912_73ee9015` |
| Kotlin | Windows JDK 21.0.8 | 17 项通过，独立原生调度和最新 nullable/canonical gates，`frontend_fixture_1793616137099_6203ca80` |
| PHP | Windows PHP 8.3.36，Workerman | 18 项通过含真实 Timer、64KiB 声明前置拒绝、canonical 配置/raw nullable wire 对拍，`frontend_fixture_1793615453610_d400db98` |
| Ruby | Windows Ruby 3.3.13，mysql2，Rails/ActionController | 17 项通过含真实后台线程、canonical 配置/raw nullable wire 对拍，`frontend_fixture_1793615588488_fb8ef540` |
| Swift | 用户批准的隔离 Linux Swift 6.2 / Vapor | 17 项通过含唯一原生生命周期自动聚合，`frontend_fixture_1793615789480_97804311`；二进制 SHA256 `ebeb31fbeed26b64196a5ebac48bc5e52797958982563a526055f15d876cc927` |
| C | Windows MSVC 19.51.36260，MHD，MariaDB connector | 19 项通过，含大于 64KiB 合法配置、events 独立 64KiB 限额、原生循环、全部共享 wire 和能力元数据对拍，`frontend_fixture_1793617185549_70a412c1` |
| C++ | Windows MSVC 19.51.36260，Drogon，MariaDB connector | 19 项通过，含独立原生循环、Drogon streamed body/CORS、全部共享 wire 和能力元数据对拍，`frontend_fixture_1793617185548_913ae440` |

证据根目录为 `.agent_tmp/20261102_frontend_db/`，对应每个 `frontend_fixture_*` 目录的 `result.json` 与各原生进程日志。PHP 超长请求、无权限请求等故意负样本可能产生预期错误日志；未处理异常和错误成功响应不能作为通过。

构建范围另行区分：Nest 是实际 Node 加载本功能和 HTTP/数据库验证通过，全项目 TypeScript 仍有三处既有诊断，不称全量编译干净。Python/PHP/Ruby 是解释器、语法/单元检查与真实框架运行，不能统称二进制编译。C/C++ 验证的是新增模块及真实 MHD/Drogon 框架 fixture 的 Windows 编译链接；原应用的完整 Windows 发布构建未验证，原有 POSIX 约束未被本任务绕过。Swift 是用户明确批准的隔离 Linux 完整 Vapor App 编译，不声称 Windows Vapor 依赖已验证。

## 真实验证中修复的问题

- Rust 路由元数据在外层权限中间件之后才可见，导致只读 token 可调用配置写入；修复实际路由中间件顺序后拒绝。
- Python HTTP 204 预检使用 JSON null body 导致 Uvicorn 协议异常；改为空响应。
- C# 物理 body 限制的 413 经错误过滤器变成非预期状态，以及 SqlSugar 告警条件参数格式错误；均在真实矩阵中修正。
- JVM 原生调度 fixture 初始化不完整、整数值浮点策略持久化不规范；修复后通过真实共享库读取。
- Ruby controller `config` 动作名覆盖 Rails 内建方法造成递归查询；改实际动作名与路由。
- PHP `http://` listen 覆盖自定义协议，导致物理大请求未早拒；以真实 Workerman TCP + FrontendHttp 验证修复。
- Swift MySQL JSON 列不能直接 decode String；通过原生 SQL 明确投影 JSON 文本后验证。
- C/C++ Windows MariaDB connector 需配置官方 `caching_sha2_password` 插件目录，未通过修改 MySQL 身份认证规避。
- C 的 MHD 回调不能在 body 阶段直接发送响应；大 Content-Length 在头阶段拒绝，流式超限停止保留正文并按协议完成有界响应。C++ streamed request 的 bodyView 不提供已消费流内容，改用有界 buffer。
- C++ 默认 OPTIONS 处理抢先返回 200，明确将采集路径交给真实来源验证；summary 投影只保留统一 pageSize，不泄漏重复 snake_case 列。

旧版本的“删除 revision 后马上断言 CH commit 已增加”测试在原生定时器持有租约时会提前断言。最终 runner 仅对真实 commit/路由可见状态做最多 30 秒轮询，不删除租约、不改数据、不固定延时伪造完成；失败会打印 revision、dirty、retry 和租约状态。旧失败报告仍保留，没有把它们算作算法修复或成功证据。

共享 `wire.json` 覆盖未知事件键剔除、合法 optional-null 默认值、Unicode/flat metadata 完整存储读取。`canonical_numbers.json` 不只测 helper：每个 producer 实际写 JSON 整数值浮点策略后由 Go 读取数据库，并用真实维护发布的 Redis round 核验相同 SHA256，避免跨语言持久化破坏共库。

## XB 单项目补充

XB 的独立 Go 矩阵 15 项通过，证据在其本仓 `.agent_tmp/20261102_frontend_db/frontend_fixture_1793613392397_78ae0ef9/result.json`。额外启动两个真实 Python 本机 HTTP 入口，经实际 AuthClient 转发到 Go 后，ClickHouse 增加两条 client 事件；没有用浏览器 mock 替代转发过程。该结果不适用于 qadmin 的其他运行时。
