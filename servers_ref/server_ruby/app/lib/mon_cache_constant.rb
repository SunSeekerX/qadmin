# 缓存监控展示分类：cacheName 为 key 前缀段，getKeys/clearCacheName 按 `${cacheName}:*` 扫描
# 覆盖 qadmin 应用缓存与登录态（app/lib/redis_keys.rb 的 qadmin:captcha/admin/sys 全部可监控类别）
# 逐字对齐 NestJS mon_cache.constant.ts。故意排除「运行态协同 key」——它们是运行态权威数据不是"缓存"，清理会破坏系统：
#   qadmin:workers / qadmin:worker:*       worker 注册表，清了 monitor 在线聚合错乱
#   qadmin:lock:cron:* / qadmin:lock:job:* 分布式锁，清了破坏多后端调度互斥
#   qadmin:admin:repeat:*                  防重复提交，短 TTL 自愈，无监控价值
module MonCacheConstant
  # cacheName 用 redis_keys.rb 的前缀段（去掉末尾 :{uid}），逐字对齐 NestJS cacheList
  CACHE_LIST = [
    { 'cacheName' => 'qadmin:captcha', 'remark' => '验证码' },
    { 'cacheName' => 'qadmin:admin:token', 'remark' => '用户Token' },
    { 'cacheName' => 'qadmin:admin:tokens', 'remark' => '用户多会话Token' },
    { 'cacheName' => 'qadmin:admin:session_token', 'remark' => '用户独立会话Token' },
    { 'cacheName' => 'qadmin:admin:version', 'remark' => 'Token版本号' },
    { 'cacheName' => 'qadmin:admin:name', 'remark' => '用户名缓存' },
    { 'cacheName' => 'qadmin:admin:nick_name', 'remark' => '昵称缓存' },
    { 'cacheName' => 'qadmin:admin:dept_id', 'remark' => '部门ID缓存' },
    { 'cacheName' => 'qadmin:admin:dept_name', 'remark' => '部门名缓存' },
    { 'cacheName' => 'qadmin:admin:permissions', 'remark' => '用户权限' },
    { 'cacheName' => 'qadmin:admin:role_keys', 'remark' => '角色标识' },
    { 'cacheName' => 'qadmin:admin:roles', 'remark' => '用户角色' },
    { 'cacheName' => 'qadmin:admin:online', 'remark' => '在线用户' },
    { 'cacheName' => 'qadmin:admin:login_attempts', 'remark' => '登录失败计数' },
    { 'cacheName' => 'qadmin:sys:config', 'remark' => '系统配置缓存' },
    { 'cacheName' => 'qadmin:sys:dict', 'remark' => '系统字典缓存' },
  ].freeze
end
