Windows Worker SSE 回归

使用现有 Windows MSVC 与 vcpkg 依赖。配置 servers_ref/server_c/tests/worker_stream，传 WORKER_STREAM_DEPS 指向 Windows 依赖前缀；构建目录使用 .agent_tmp/20261129_worker_native/build。

用 Windows Node 执行 servers_ref/server_c/tests/worker_stream/verify_worker_stream.mjs。脚本在随机本地端口运行 C/libmicrohttpd 与 C++/Drogon 原生 fixture，所有状态只存 fixture 内存，不连接数据库或 Redis；正常结束通过本实例 stop 接口退出，失败时仅回收脚本创建的子进程。

验证首帧 snapshot、cluster 投影、变更 patch、心跳、共享采样、运行中撤权、断线重连与最后连接关闭后停止采样。实际 JWT/Redis/DB 仍由原鉴权入口负责，本测试替换身份与采样数据源，不能代替生产真实会话撤权验收。

追加 --tenant-only 可单独验证非0租户自然到期后关闭已有流、拒绝重连及恢复后的完整快照。C 生产流复用 db_tenant_valid，C++ 复用含 TenantService.validTenant 的完整 JwtAuthFilter。

生产新增 stream 实现和实际路由控制器均由 Windows 工具编译。compat/unistd.h 及既有 windows_c_compat.h 仅为旧 POSIX 控制器提供测试编译声明，不改第三方或生产源码；完整旧 C/C++ 应用的 Windows 移植不在本次范围。
