# qadmin API 测试（跨后端）

对三套同构后端（NestJS / Go / Rust）的接口做几件事：

1. **单后端契约测试** — 验证接口「能用 + 返回的数据结构正确」（zod 校验），含正向 + 负向（鉴权/校验/业务异常）。
2. **CRUD 闭环测试** — 写操作 create→反查→get→update→delete→确认删除 串联跑通，数据自清理。
3. **破坏性操作测试** — 清缓存/清日志/强退/重置诊断密钥真实执行，并验证登录态自愈。
4. **跨后端一致性对比** — 只读接口打到 NestJS / Go / Rust 对比响应字段结构与类型；负向用例对比错误契约（状态码 + code + errCode）是否一致。

> 移植自 `llysc/tests` 的同款 harness，适配 qadmin（多租户 `tenant-id` 登录、AjaxResult 响应、各后端端口/前缀）。

## 结构

```
tests/
├── lib/                  # 框架：env / http_client / auth / redis / validator / fixtures
│                         #   contract_runner（无状态端点）/ lifecycle_runner（CRUD 闭环）/ schemas / types
├── contracts/
│   ├── base/             # 基座模块只读+负向契约：app/auth/user/role/dept/menu/dict/config/post/notice/monitor
│   ├── biz/              # 业务模块契约：i18n/api_log/sensitive_word/notify/nav/external/monitor_extended
│   └── lifecycle/        # CRUD 闭环定义：user/role/dept/menu/dict/config/post/notice/sensitive_word/
│                         #   notify/nav/mail_account/sms_channel/monitor_destructive
├── cases/
│   ├── 01_base/          # 单后端只读+负向契约入口
│   ├── 02_lifecycle/     # CRUD 闭环入口
│   ├── 03_biz/           # 业务模块契约入口
│   └── 04_destructive/   # 破坏性操作入口（必须最后跑：清缓存会清登录态、清日志影响日志断言）
├── compare/              # 跨后端对比引擎（compare_core + run_compare）
└── .env.{nestjs,go,rust,compare}   # 各后端连接配置
```

## 后端地址约定（dev）

| 后端 | URL | API 前缀 | 库 |
|------|-----|----------|----|
| NestJS | http://localhost:3000 | `/api` | qadmin_dev |
| Go | http://localhost:9711 | `/api-go` | qadmin_dev |
| Rust | http://localhost:9811 | `/api` | qadmin_dev |

> 三端共用 `qadmin_dev` + 同一 Redis。登录走系统租户：请求头 `tenant-id: 0`，账号 `admin/admin123`。
> 登录接口会解析 User-Agent，HttpClient 已默认带 UA（不带会 500）。

## 准备

```bash
cd tests
pnpm install        # 或 npm install
# 起依赖 + 导库（见 server/README）：仓库根执行 npm run setup
# 起要测的后端：server 用 npm run dev；server_go 用 go run ./cmd/server；server_rust 用 just run
```

## 跑测试

```bash
pnpm test          # 测 NestJS（默认 .env.nestjs，跑全部 cases）
pnpm test:go       # 测 Go
pnpm test:rust     # 测 Rust
pnpm test:watch    # 监听模式
pnpm test:compare  # 跨后端一致性对比：只读结构 + 负向错误契约（含 biz，读 .env.compare）
```

## 断言口径（实测后端三种异常形态各不同）

| 期望 (`expect`) | HTTP | body.code | 用途 |
|------|------|-----------|------|
| `success`（默认） | 2xx | 200 | 正常请求，schema 通过 |
| `unauthorized` | 200 | 401 | 鉴权失败（ApiException 把 401 压成 HTTP 200） |
| `validation` | 400 | 400 | DTO 校验失败（errCode=VALIDATION_FAILED） |
| `bizError` | 200 | 非 200 | 重复唯一键/非法状态等业务异常 |

负向用例在契约里标 `expect`；`unauthorized` 用例由 runner 故意不带 token。

## CRUD 闭环（写操作）

测试数据按端加前缀（`qa_test_<后端>_`，由 `.env.*` 的 `BACKEND` 决定），残留可归因到后端；但写套件含改共享单例（admin 资料、种子行、全局缓存）的步骤，**须单后端串行跑**（详见 CLAUDE.md 执行模型）。`contracts/lifecycle/*.lifecycle.ts` 定义步骤串：
- 步骤间共享 `ctx.vars`（create 不回 id 的接口靠唯一字段反查）
- 测试数据统一 `qa_test_<后端>_` 前缀（`lib/test_data.ts`，按 `BACKEND`），跑完即删，失败有 `cleanup` 兜底
- 写接口返回 404/501（被承诺对齐 NestJS 的后端缺该接口）→ 判失败暴露同构缺口，不再静默 skip（aborted 让后续依赖步骤连带 skip，避免级联噪音）

## 破坏性操作（真实执行）

`monitor_destructive.lifecycle.ts` 真实清日志/清缓存/强退/重置诊断密钥。安全前提：影响的都是可重建/可重登数据。`clearCacheAll` 会清掉登录态，故放最后并随即重登验证自愈；强退退的是临时开的第二会话，不动测试自身 token。

## 跨后端一致性对比

**两遍**：① 只读端点（含 biz，**仅 GET**，排除有副作用的 POST/PUT/DELETE 成功端点）对比**字段存在性 + 值类型**（不比标量值，规避跨语言序列化噪音）；② 负向端点对比**错误契约**（状态码 + body.code + errCode，不比 msg）。契约来源 `contracts/registry`，与单后端 cases 同一份。结构差异 / 状态码不一致 / 负向错误契约不一致 → 非 0 退出（可接 CI）。

## 加新模块/端点

1. 只读+负向：在 `contracts/base|biz/` 写契约（参考 `post.contract.ts`），负向端点填 `expect`。
2. 写操作闭环：在 `contracts/lifecycle/` 写 `defineLifecycle`（参考 `post.lifecycle.ts`），数据用 `TEST_PREFIX`。
3. **注册到 `contracts/registry.ts`**：往 `BASE_CONTRACTS`/`BIZ_CONTRACTS` 加一项 → 单后端 cases 与跨端 compare 自动同源覆盖（lifecycle 另在 `cases/02_lifecycle/crud.test.ts` 注册）。
4. 带 `:param` 的只读端点：在 `lib/fixtures.ts` 的 `LIST_SOURCES` 注册对应 list 接口（取真实 id）。

## 说明 / 注意

- zod schema 有意写得「结构紧、字段松」（断言关键字段 + 类型，其余 `passthrough`）。
- `coverage_gate`：整组只读契约一个都没验证到（后端没起/库为空）会红灯，避免「假绿」。
- `user/list`、`notice/list` 在当前 dev 库可能返回空（数据范围/无种子），带 id 的详情用例会显式 skip 而非假装通过。
- Go/Rust 基座若某端点未实现，对比会显示 `status_mismatch` 或 `insufficient`——这正是要发现的差异。

