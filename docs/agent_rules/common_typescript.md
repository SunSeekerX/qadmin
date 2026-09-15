# 通用 JS/TS 与 NestJS 细则

修改或评审 JS/TS（含 Vue script）时读取。NestJS 章节仅适用于该运行时，不能把其目录、DTO 或 ORM 约定套给其他语言。

## JS/TS 通用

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

## NestJS（适用 NestJS + TypeORM + MySQL 技术栈）

### 导入规范

- 项目内导入用 src/ 前缀；同目录用 ./，同模块一两层 ../ 可用，超两层改 src/（仅调整本次改动涉及的导入）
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
- 只有确认该批无副作用的确定性数据错误才逐条重试定位；超时、断连等结果未知时不得以 INSERT 原子性推断未写入

### 开发与调试

- NestJS dev 用 npm run dev，勿用 bun run dev（bun 作父进程时 Windows 下 Ctrl+C 关停日志按 GBK 乱码；bun 只跑应用本体没问题）；链路 = 包装脚本显式用 node 跑 → swc 编译 → --exec bun 跑应用；swc 不做类型检查，交给 IDE
- swagger 不用 CLI 插件（swc 不支持其编译期 transformer），DTO 文档手写 @ApiProperty
