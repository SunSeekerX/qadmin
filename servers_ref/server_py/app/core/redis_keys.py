# Redis Schema Registry — 逐字对齐 NestJS sys_redis_keys.ts（全 qadmin: 前缀、snake_case 段名）
class FrontendKeys:
    dirty='qadmin:monitor:frontend:dirty'
    revision='qadmin:monitor:frontend:revision'
    lease='qadmin:monitor:frontend:lease'
    alert_round='qadmin:monitor:frontend:alert_round'
    cleanup_round='qadmin:monitor:frontend:cleanup_round'
    retry='qadmin:monitor:frontend:retry'
    rollup_errors='qadmin:monitor:frontend:rollup_errors'
    alert_states='qadmin:monitor:frontend:alert_states'

# 与 Nest/Go/Rust/Kotlin 共用同一 Redis，key 结构必须逐字一致，否则鉴权/在线/缓存互不识别
# [人工决策-2026-06-28 19:17:54] 原"裸前缀 admin:/sys:/captcha:"口径与 NestJS 代码不符，统一改为 qadmin: 全前缀对齐真值源


# ========== 验证码 ==========
class CaptchaKeys:
    @staticmethod
    def img(uuid: str) -> str:
        return f"qadmin:captcha:{uuid}"


# ========== 管理员 ==========
class AdminKeys:
    @staticmethod
    def token(user_id: int | str) -> str:
        return f"qadmin:admin:token:{user_id}"

    @staticmethod
    def tokens(user_id: int | str) -> str:
        return f"qadmin:admin:tokens:{user_id}"

    @staticmethod
    def session_token(user_id: int | str, sid: str) -> str:
        return f"qadmin:admin:session_token:{user_id}:{sid}"

    @staticmethod
    def profile(user_id: int | str) -> tuple[str, ...]:
        return (
            AdminKeys.name(user_id), AdminKeys.nick_name(user_id), AdminKeys.dept_id(user_id),
            AdminKeys.dept_name(user_id), AdminKeys.permissions(user_id), AdminKeys.role_keys(user_id), AdminKeys.roles(user_id),
        )

    @staticmethod
    def version(user_id: int | str) -> str:
        return f"qadmin:admin:version:{user_id}"

    @staticmethod
    def name(user_id: int | str) -> str:
        return f"qadmin:admin:name:{user_id}"

    @staticmethod
    def nick_name(user_id: int | str) -> str:
        return f"qadmin:admin:nick_name:{user_id}"

    @staticmethod
    def dept_id(user_id: int | str) -> str:
        return f"qadmin:admin:dept_id:{user_id}"

    @staticmethod
    def dept_name(user_id: int | str) -> str:
        return f"qadmin:admin:dept_name:{user_id}"

    @staticmethod
    def permissions(user_id: int | str) -> str:
        return f"qadmin:admin:permissions:{user_id}"

    @staticmethod
    def role_keys(user_id: int | str) -> str:
        return f"qadmin:admin:role_keys:{user_id}"

    @staticmethod
    def roles(user_id: int | str) -> str:
        return f"qadmin:admin:roles:{user_id}"

    @staticmethod
    def online(user_id: int | str) -> str:
        return f"qadmin:admin:online:{user_id}"

    @staticmethod
    def online_session(user_id: int | str, session_id: str) -> str:
        return f"qadmin:admin:online:{user_id}:{session_id}"

    @staticmethod
    def online_pattern(user_id: int | str) -> str:
        return f"qadmin:admin:online:{user_id}:*"

    @staticmethod
    def login_attempts(ip: str) -> str:
        return f"qadmin:admin:login_attempts:{ip}"

    @staticmethod
    def repeat_submit(url: str) -> str:
        return f"qadmin:admin:repeat:{url}"

    @staticmethod
    def throttle(name: str, ip: str) -> str:
        return f"qadmin:admin:throttle:{name}:{ip}"


# ========== 系统配置/字典 ==========
class SysKeys:
    @staticmethod
    def config(config_key: str) -> str:
        return f"qadmin:sys:config:{config_key}"

    @staticmethod
    def dict(dict_type: str) -> str:
        return f"qadmin:sys:dict:{dict_type}"


# ========== TTL（秒）==========
class SysRedisKeyTTL:
    CAPTCHA = 300
    LOGIN_ATTEMPTS = 3600
    DICT_CACHE = 86_400
    CONFIG_CACHE = 86_400


# ========== 定时任务分布式锁（对齐 NestJS JobLockKeys + 项目决策 2026-06-14 方案 A）==========
class JobLockKeys:
    # API 日志清理任务锁（owner token）
    api_log_cleanup = "lock:job:apiLogCleanup"

    # cron 任务分钟级互斥锁：多 worker 同分钟只跑一次
    @staticmethod
    def cron(job_id: int | str, unix_minute: int) -> str:
        return f"qadmin:lock:cron:{job_id}:{unix_minute}"

    @staticmethod
    def running(job_id: int | str) -> str:
        return f"qadmin:lock:cron:running:{job_id}"

    @staticmethod
    def last_tick(lang: str, job_id: int | str) -> str:
        return f"qadmin:cron:lastTickMinute:{lang}:{job_id}"


class JobLockTTL:
    API_LOG_CLEANUP_MS = 300_000  # 5 分钟
    CRON_MS = 90_000  # 90 秒（覆盖一个分钟窗口 + 余量）


# ========== 配置同步（跨后端契约，与 Nest/Go/Rust 逐字一致）==========
# 配置变更后 INCR version 再 PUBLISH，使持有 L1 内存缓存的后端（NestJS）失效重载
class ConfigSyncKeys:
    # String: 配置版本号（INCR，跨进程广播用）
    version = "qadmin:config:version"
    # Pub/Sub channel: 配置变更通知，发布新版本号字符串
    refresh_channel = "qadmin:config:refresh"


# ========== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，与 NestJS/Go/Rust 逐字一致）==========
# cmd_channel: 采样指令广播（Pub/Sub）；result: 目标 worker 采完写入的结果 JSON，发起方轮询取回后删除
class DiagProfileKeys:
    cmd_channel = "qadmin:diag:profile:cmd"

    @staticmethod
    def result(request_id: str, worker_id: str) -> str:
        return f"qadmin:diag:profile:result:{request_id}:{worker_id}"


class DiagProfileKeyTTL:
    RESULT = 120  # 秒，对齐 NestJS DiagProfileKeyTTL.RESULT


# ========== 代理池（qadmin:proxy:* 逐字对齐 NestJS proxy_redis_keys.ts，跨后端共用同一 Redis）==========
# 数据面运行态(stats/configs/groupMembers)由 NestJS/Go 数据面写入，py 为管理端：
# 读 stats 做 route-stats/context-stats，写 configs/groupMembers/version 做配置同步广播
class ProxyPoolKeys:
    # Hash: proxyId -> JSON(ProxyStaticConfig)
    configs = "qadmin:proxy:configs"
    # Hash: groupId -> JSON(ProxyGroup)
    groups = "qadmin:proxy:groups"
    # String: 路由表版本号（管理端每次更新 INCR）
    route_version = "qadmin:proxy:route:version"
    # 前缀：分组成员 key（SCAN/strip 用）
    group_members_prefix = "qadmin:proxy:group:members:"
    # SCAN 通配符：分组成员
    group_members_pattern = "qadmin:proxy:group:members:*"
    # 前缀：运行时统计 key（SCAN/strip 用）
    stats_prefix = "qadmin:proxy:stats:"
    # SCAN 通配符：运行态
    stats_pattern = "qadmin:proxy:stats:*"
    # SCAN 时过滤 probe key 的后缀
    stats_probe_suffix = ":probe"
    # Pub/Sub channel: 配置变更通知广播
    config_changed_channel = "qadmin:proxy:config-changed"
    # String: 健康检查 leader election 锁
    health_check_lock = "qadmin:proxy:health_check_lock"

    @staticmethod
    def group_members(gid: int) -> str:
        return f"qadmin:proxy:group:members:{gid}"

    @staticmethod
    def stats(proxy_id: int, ctx: str) -> str:
        return f"qadmin:proxy:stats:{proxy_id}:{ctx}"

    @staticmethod
    def stats_keys(proxy_id: int) -> str:
        return f"qadmin:proxy:stats_keys:{proxy_id}"

    @staticmethod
    def health_history(proxy_id: int) -> str:
        return f"qadmin:proxy:health_history:{proxy_id}"


class ProxyPoolKeyTTL:
    HEALTH_HISTORY = 7 * 24 * 60 * 60  # 7 天
    STATS = 120  # 运行态分片 key TTL（秒）


class ProxyPoolKeyLimits:
    HEALTH_HISTORY_MAX = 50


# TLS 指纹配置变更广播（与 NestJS TlsFingerprintKeys 逐字一致）
class TlsFingerprintKeys:
    changed_channel = "qadmin:tls_fp:changed"
    version_key = "qadmin:tls_fp:version"


# 压测任务（与 NestJS ProxyStressKeys 逐字一致）
class ProxyStressKeys:
    # String: 活跃任务计数（INCR/DECR 原子操作，限制全局并发）
    active_count = "qadmin:proxy:stress:active_count"

    @staticmethod
    def task(task_id: str) -> str:
        return f"qadmin:proxy:stress:task:{task_id}"

    @staticmethod
    def tenant_tasks(tenant_id: int) -> str:
        return f"qadmin:proxy:stress:tenant:{tenant_id}:tasks"

    @staticmethod
    def progress_channel(task_id: str) -> str:
        return f"qadmin:proxy:stress:progress:{task_id}"

    @staticmethod
    def stop_channel(task_id: str) -> str:
        return f"qadmin:proxy:stress:stop:{task_id}"


class ProxyStressKeyTTL:
    TASK = 10 * 60  # 10 分钟
    ACTIVE_COUNT = 30 * 60  # 兜底 TTL


class ProxyStressKeyLimits:
    MAX_CONCURRENT_TASKS = 2


# compare-and-delete：仅当锁 owner 匹配才 DEL（防误删其他 worker 的锁）
RELEASE_LOCK_LUA = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end"


# ========== worker 注册（对齐 Rust mon_worker_service / Go monitor_service）==========
WORKERS_KEY = "qadmin:workers"
WORKER_HEARTBEAT_TTL_MS = 30_000
WORKER_SNAPSHOT_TTL_SEC = 60


def worker_heartbeat_key(worker_id: str) -> str:
    return f"qadmin:worker:{worker_id}:heartbeat"


def worker_snapshot_key(worker_id: str, snapshot_type: str) -> str:
    return f"qadmin:worker:{worker_id}:snapshot:{snapshot_type}"


# ========== 登录态/权限缓存失效（对齐 NestJS sys_redis_keys.ts clearUserSessionCache(Batch)）==========
# 角色/菜单/数据权限/用户角色变更后调用，删 token/权限/角色/资料/在线态并自增版本号，
# 使存量 JWT 在 validate_token 处失效，强制重登；防旧权限随会话 TTL 继续放行


async def clear_user_sessions(user_id: int | str) -> None:
    from app.infra.redis import redis

    await redis.delete(AdminKeys.token(user_id), AdminKeys.tokens(user_id), AdminKeys.online(user_id))
    for pattern in (AdminKeys.session_token(user_id, "*"), AdminKeys.online_pattern(user_id)):
        async for key in redis.scan_iter(match=pattern, count=50):
            await redis.delete(key)


_REVOKE_SESSION = """
local removed = redis.call('SREM', KEYS[1], ARGV[1])
if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end
if KEYS[4] and redis.call('GET', KEYS[4]) == ARGV[1] then removed = redis.call('DEL', KEYS[4]) end
if removed > 0 then redis.call('DEL', KEYS[3]) end
return removed
"""


async def revoke_admin_session(user_id: int | str, sid: str, token: str) -> None:
    from app.infra.redis import redis

    keys = [AdminKeys.tokens(user_id), AdminKeys.token(user_id)]
    if sid:
        keys.extend([AdminKeys.online_session(user_id, sid), AdminKeys.session_token(user_id, sid)])
    else:
        keys.append(AdminKeys.online(user_id))
    await redis.eval(_REVOKE_SESSION, len(keys), *keys, token)


# 失效某用户全部登录态缓存并自增版本号（版本号存在=用户在线才自增）
async def clear_user_session_cache(user_id: int | str) -> None:
    from app.infra.redis import redis

    await redis.delete(*AdminKeys.profile(user_id))
    await clear_user_sessions(user_id)
    if await redis.exists(AdminKeys.version(user_id)):
        await redis.incr(AdminKeys.version(user_id))


# 批量失效（角色/菜单变更通常影响多个用户）
async def clear_user_session_cache_batch(user_ids) -> None:
    for user_id in user_ids:
        await clear_user_session_cache(user_id)
