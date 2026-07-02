# 代理池业务模块（对齐 NestJS src/modules_biz/proxy_pool/）
# py 为管理端：CRUD + 配置写 Redis 广播 + 健康/质量探测 + TLS 指纹管理 + 压测 SSE；
# 数据面运行态（路由表/熔断/选路）由 NestJS/Go 数据面承载，py 只读共享 Redis 做展示；
# ClickHouse 统计端点优雅降级（py 无 CH 客户端，返回 connected:false）
