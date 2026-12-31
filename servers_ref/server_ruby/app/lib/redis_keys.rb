# Redis Schema Registry —— 跨后端逐字一致契约，禁止在 service 硬编码 key 字符串
# 全 qadmin: 前缀 + snake_case 段名，逐字对齐 NestJS sys_redis_keys.ts / PHP RedisKeys.php
module RedisKeys
  # dirty/revision persistent; lease60s; alert_round1d; cleanup_round2d;
  # retry/errors bounded to retained hours; alert_states10000 max with31d TTL.
  FRONTEND_PREFIX = 'qadmin:monitor:frontend:'.freeze
  module_function

  # ========== 验证码 ==========
  def captcha_img(uuid) = "qadmin:captcha:#{uuid}"

  # ========== 管理员（与 NestJS 逐字一致）==========
  def admin_token(uid) = "qadmin:admin:token:#{uid}"            # String: JWT
  def admin_tokens(uid) = "qadmin:admin:tokens:#{uid}"          # Set: 多会话 token
  def admin_session_token(uid, sid) = "qadmin:admin:session_token:#{uid}:#{sid}"
  def admin_version(uid) = "qadmin:admin:version:#{uid}"        # String: 密码版本号
  def admin_name(uid) = "qadmin:admin:name:#{uid}"
  def admin_nick_name(uid) = "qadmin:admin:nick_name:#{uid}"
  def admin_dept_id(uid) = "qadmin:admin:dept_id:#{uid}"
  def admin_dept_name(uid) = "qadmin:admin:dept_name:#{uid}"
  def admin_permissions(uid) = "qadmin:admin:permissions:#{uid}"  # String: JSON 数组
  def admin_role_keys(uid) = "qadmin:admin:role_keys:#{uid}"      # String: JSON 数组
  def admin_roles(uid) = "qadmin:admin:roles:#{uid}"             # String: JSON 数组
  def admin_online(uid) = "qadmin:admin:online:#{uid}"           # 旧格式单键（兼容）
  def admin_online_session(uid, sid) = "qadmin:admin:online:#{uid}:#{sid}"
  def admin_online_pattern(uid) = "qadmin:admin:online:#{uid}:*"
  def admin_cache_keys(uid)
    [admin_name(uid), admin_nick_name(uid), admin_dept_id(uid), admin_dept_name(uid),
     admin_permissions(uid), admin_role_keys(uid), admin_roles(uid)]
  end
  ADMIN_ONLINE_ALL_PATTERN = 'qadmin:admin:online:*'.freeze       # SCAN 模式：全部用户在线 key（在线列表聚合）
  ADMIN_ONLINE_PREFIX = 'qadmin:admin:online'.freeze              # 强退时从 tokenKey 反解 userId
  def admin_login_attempts(ip) = "qadmin:admin:login_attempts:#{ip}"

  # ========== Worker Registry（跨语言协同契约）==========
  WORKERS = 'qadmin:workers'.freeze
  def worker_heartbeat(wid) = "qadmin:worker:#{wid}:heartbeat"
  def worker_snapshot(wid, type) = "qadmin:worker:#{wid}:snapshot:#{type}"

  # ========== Cron 调度（跨后端契约）==========
  def cron_window_lock(job_id, minute_bucket) = "qadmin:lock:cron:#{job_id}:#{minute_bucket}"
  # 禁止并发运行锁（concurrent='1' 时）
  def cron_run_lock(job_id) = "qadmin:lock:cron:running:#{job_id}"
  # 本端 misfire 补偿（非跨端互斥），lang 标签用本语言名 ruby
  def cron_last_tick_minute(job_id) = "qadmin:cron:lastTickMinute:ruby:#{job_id}"
  WINDOW_LOCK_TTL_MS = 90_000     # 分钟桶锁 SET NX PX90s，不释放靠 TTL 过期
  RUN_LOCK_TTL_MS = 3_600_000     # 禁止并发运行锁 PX 1h

  # ========== 系统配置/字典缓存（与 NestJS SysKeys 逐字一致）==========
  def sys_config(config_key) = "qadmin:sys:config:#{config_key}"           # String: 配置值
  SYS_CONFIG_PATTERN = 'qadmin:sys:config:*'.freeze                        # SCAN 模式：全部配置缓存
  def sys_dict(dict_type) = "qadmin:sys:dict:#{dict_type}"                 # String: JSON 数组字典数据
  SYS_DICT_PATTERN = 'qadmin:sys:dict:*'.freeze                            # SCAN 模式：全部字典缓存
  def sys_web_config(uid) = "qadmin:sys:web_config:#{uid}"                 # String: JSON Web 用户配置
  def sys_table_config(uid, table) = "qadmin:sys:table_config:#{uid}:#{table}"

  # ========== 配置同步（跨后端契约，与 NestJS ConfigSyncKeys 逐字一致）==========
  CONFIG_VERSION = 'qadmin:config:version'.freeze     # String: 配置版本号（INCR 广播用）
  CONFIG_REFRESH = 'qadmin:config:refresh'.freeze     # Pub/Sub channel: 配置变更通知

  # ========== 资源监控（与 NestJS SysKeys 逐字一致）==========
  REDIS_MEM_SNAPSHOT = 'qadmin:sys:mem_snapshot'.freeze    # List: Redis 内存采样快照，最多 MEM_SNAPSHOT_MAX 条
  MEM_SNAPSHOT_MAX = 168                                   # 每小时一次≈7天

  # ========== Cron Tracker 共享状态（跨后端契约，与 NestJS CronTrackerKeys 逐字一致）==========
  CRON_TRACKER_LAST_RUNS = 'qadmin:cron:last_runs'.freeze  # Hash: field=taskName, value=JSON(LastRun)
  CRON_TRACKER_DISABLED = 'qadmin:cron:disabled'.freeze    # Set: member=taskName（被禁用的任务）
  CRON_TRACKER_FAILURES = 'qadmin:cron:failures'.freeze    # Hash: field=taskName, value=连续失败次数
  def cron_tracker_lock(name) = "qadmin:lock:cron:tracker:#{name}"  # String(owner token): trackWithLock 单任务锁

  # ========== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，NestJS/Go/Rust 共用）==========
  DIAG_PROFILE_CMD_CHANNEL = 'qadmin:diag:profile:cmd'.freeze  # Pub/Sub 频道：采样指令广播
  def diag_profile_result(request_id, worker_id) = "qadmin:diag:profile:result:#{request_id}:#{worker_id}"
  TTL_DIAG_PROFILE_RESULT = 120     # 采样结果 TTL（秒）

  # ========== TTL（秒，除标注 MS）==========
  TTL_CAPTCHA = 300
  TTL_LOGIN_ATTEMPTS = 3600
  TTL_HEARTBEAT_MS = 30_000     # worker 心跳 TTL
  HEARTBEAT_RENEW_SEC = 10      # 心跳续期间隔
  TTL_SNAPSHOT_SEC = 60         # worker 快照
  TTL_CONFIG_CACHE = 86_400     # 配置缓存 24 小时（手动刷新仍可用）
  TTL_DICT_CACHE = 86_400       # 字典缓存 24 小时（手动刷新仍可用）
end
