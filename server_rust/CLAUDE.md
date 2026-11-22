# CLAUDE.md - server_rust

Go 主线的兼容后端，继续保持与 Go/NestJS 的共享接口与存储契约；结构检查以 init.sql 为基准。

- 技术栈：Axum 0.8 + SeaORM + fred.rs + Tokio，crates/ 模块化架构，开发端口 9811
- 遵守根 CLAUDE.md「多后端架构与协同契约」；所有后端共享同一个 MySQL + Redis，表命名对齐同源项目（llysc）：系统表 sys_ 前缀，监控表 mon_ 前缀
- 业务 crate：mod_biz_nav（导航）、mod_biz_tenant（多租户）、mod_biz_gen（代码生成，产出 Rust+Vue 模板）
- i18n 错误码契约在 crates/core/src/i18n/（catalog 与 NestJS 逐字一致）；lang 用 tokio::task_local! 贯穿请求，AppError::Biz 在 into_response 按 lang 渲染
- tenant context 用 tokio::task_local!

## 常用命令

just dev             # 热重载（需 cargo-watch）
just run             # 单次编译运行
cargo check          # 类型检查（不构建 binary）
cargo build --release  # release 构建
cargo test           # 跑 Rust 单元测试

APP_ENV 默认 development，无需显式设置。
