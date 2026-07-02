// 缓存监控展示分类：cacheName 为 key 前缀段，getKeys/clearCacheName 按 `${cacheName}:*` 扫描
// 覆盖 qadmin 应用缓存与登录态（src/modules/sys_redis_keys.ts 的 qadmin:captcha/admin/sys 全部可监控类别）
// 故意排除「运行态协同 key」——它们是运行态权威数据不是"缓存"，清理会破坏系统：
//   qadmin:workers / qadmin:worker:*       worker 注册表，清了 monitor 在线聚合错乱
//   qadmin:lock:cron:* / qadmin:lock:job:* 分布式锁，清了破坏多后端调度互斥
//   qadmin:admin:repeat:*                  防重复提交，短 TTL 自愈，无监控价值

import { AdminKeyPrefix, CaptchaKeyPrefix, SysKeyPrefix } from 'src/modules/sys_redis_keys'

export const cacheList = [
  { cacheName: CaptchaKeyPrefix, remark: '验证码' },
  { cacheName: AdminKeyPrefix.token, remark: '用户Token' },
  { cacheName: AdminKeyPrefix.tokens, remark: '用户多会话Token' },
  { cacheName: AdminKeyPrefix.version, remark: 'Token版本号' },
  { cacheName: AdminKeyPrefix.name, remark: '用户名缓存' },
  { cacheName: AdminKeyPrefix.nickName, remark: '昵称缓存' },
  { cacheName: AdminKeyPrefix.deptId, remark: '部门ID缓存' },
  { cacheName: AdminKeyPrefix.deptName, remark: '部门名缓存' },
  { cacheName: AdminKeyPrefix.permissions, remark: '用户权限' },
  { cacheName: AdminKeyPrefix.roleKeys, remark: '角色标识' },
  { cacheName: AdminKeyPrefix.roles, remark: '用户角色' },
  { cacheName: AdminKeyPrefix.online, remark: '在线用户' },
  { cacheName: AdminKeyPrefix.loginAttempts, remark: '登录失败计数' },
  { cacheName: SysKeyPrefix.config, remark: '系统配置缓存' },
  { cacheName: SysKeyPrefix.dict, remark: '系统字典缓存' },
]
