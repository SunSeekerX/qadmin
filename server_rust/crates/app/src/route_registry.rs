// 路由元数据注册表初始化
// 将各模块中需要全局 middleware（permission_guard/operation_log/role_guard/repeat_submit/data_scope）读取的 RouteMetadata
// 注册到 perm_registry，供 middleware 通过 MatchedPath 查找。
// permission_guard 已提升为全局 route_layer，所有需要权限校验的路由必须在此注册 required_perms。

use qadmin_core::auth::{
  BusinessType, DataScopeOpt, Logical, RepeatSubmitOpt, RouteMetadata,
  log_op, log_op_no_req, log_op_no_resp, perm, perms, roles, public,
};
use qadmin_core::perm_registry;

pub fn init() {
  // ==================== mod_system ====================
  // 用户管理
  perm_registry::register_group(&[
    ("GET", "/system/user/list"),
    ("GET", "/system/user/{userId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:query")),
    data_scope: Some(DataScopeOpt { dept_alias: "d".to_string(), user_alias: "user2".to_string() }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/user"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:add")),
    log_option: Some(log_op("用户管理", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/user"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:edit")),
    log_option: Some(log_op("用户管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/user/{userId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:remove")),
    log_option: Some(log_op("用户管理", BusinessType::Delete)),
    ..Default::default()
  });
  // 获取岗位和角色选项（add 或 edit 任一权限）
  perm_registry::register_group(&[
    ("GET", "/system/user"),
  ], RouteMetadata {
    required_perms: Some(perms(&["system:user:add", "system:user:edit"], Logical::Or)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/user/profile"),
  ], RouteMetadata {
    log_option: Some(log_op("用户管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/user/profile/updatePwd"),
  ], RouteMetadata {
    log_option: Some(log_op("用户管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/user/profile/avatar"),
  ], RouteMetadata {
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/user/resetPwd"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:resetPwd")),
    log_option: Some(log_op("用户管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/system/user/authRole/{userId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/user/authRole"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:edit")),
    log_option: Some(log_op("用户管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/user/changeStatus"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:edit")),
    log_option: Some(log_op("用户管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/user/export"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:export")),
    log_option: Some(log_op_no_resp("用户管理", BusinessType::Export)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    data_scope: Some(DataScopeOpt { dept_alias: "d".to_string(), user_alias: "user2".to_string() }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/user/importTemplate"),
    ("POST", "/system/user/importData"),
  ], RouteMetadata {
    required_perms: Some(perm("system:user:import")),
    log_option: Some(log_op_no_req("用户管理", BusinessType::Import)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });

  // 角色管理
  perm_registry::register_group(&[
    ("GET", "/system/role/list"),
    ("GET", "/system/role/{roleId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/role"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:add")),
    log_option: Some(log_op("角色管理", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/role"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:edit")),
    log_option: Some(log_op("角色管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/role/{roleId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:remove")),
    log_option: Some(log_op("角色管理", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/role/dataScope"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:edit")),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/role/changeStatus"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:edit")),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/role/export"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:export")),
    log_option: Some(log_op_no_resp("角色管理", BusinessType::Export)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/system/role/authUser/allocatedList"),
    ("GET", "/system/role/authUser/unallocatedList"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/role/authUser/cancel"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:edit")),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/role/authUser/cancelAll"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:edit")),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/role/authUser/selectAll"),
  ], RouteMetadata {
    required_perms: Some(perm("system:role:edit")),
    ..Default::default()
  });

  // 菜单管理
  perm_registry::register_group(&[
    ("GET", "/system/menu/list"),
    ("GET", "/system/menu/treeselect"),
    ("GET", "/system/menu/list/exclude/{menuId}"),
    ("GET", "/system/menu/roleMenuTreeselect/{roleId}"),
    ("GET", "/system/menu/{menuId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:menu:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/menu"),
  ], RouteMetadata {
    required_perms: Some(perm("system:menu:add")),
    log_option: Some(log_op("菜单管理", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/menu"),
  ], RouteMetadata {
    required_perms: Some(perm("system:menu:edit")),
    log_option: Some(log_op("菜单管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/menu/{menuId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:menu:remove")),
    log_option: Some(log_op("菜单管理", BusinessType::Delete)),
    ..Default::default()
  });

  // 部门管理
  perm_registry::register_group(&[
    ("GET", "/system/dept/list"),
    ("GET", "/system/dept/treeselect"),
    ("GET", "/system/dept/list/exclude/{deptId}"),
    ("GET", "/system/dept/roleDeptTreeselect/{roleId}"),
    ("GET", "/system/dept/{deptId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dept:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/dept"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dept:add")),
    log_option: Some(log_op("部门管理", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/dept"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dept:edit")),
    log_option: Some(log_op("部门管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/dept/{deptId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dept:remove")),
    log_option: Some(log_op("部门管理", BusinessType::Delete)),
    ..Default::default()
  });

  // 岗位管理
  perm_registry::register_group(&[
    ("GET", "/system/post/list"),
    ("GET", "/system/post/{postId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:post:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/post"),
  ], RouteMetadata {
    required_perms: Some(perm("system:post:add")),
    log_option: Some(log_op("岗位管理", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/post"),
  ], RouteMetadata {
    required_perms: Some(perm("system:post:edit")),
    log_option: Some(log_op("岗位管理", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/post/{postId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:post:remove")),
    log_option: Some(log_op("岗位管理", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/post/export"),
  ], RouteMetadata {
    required_perms: Some(perm("system:post:export")),
    log_option: Some(log_op_no_resp("岗位管理", BusinessType::Export)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });

  // 字典类型
  perm_registry::register_group(&[
    ("GET", "/system/dict/type/list"),
    ("GET", "/system/dict/type/optionselect"),
    ("GET", "/system/dict/type/{dictId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/dict/type"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:add")),
    log_option: Some(log_op("字典类型", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/dict/type"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:edit")),
    log_option: Some(log_op("字典类型", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/dict/type/{dictId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:remove")),
    log_option: Some(log_op("字典类型", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/dict/type/refreshCache"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:remove")),
    log_option: Some(log_op("字典类型", BusinessType::Clean)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/dict/type/export"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:export")),
    log_option: Some(log_op_no_resp("字典类型", BusinessType::Export)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });

  // 字典数据
  perm_registry::register_group(&[
    ("GET", "/system/dict/data/list"),
    ("GET", "/system/dict/data/type/{dictType}"),
    ("GET", "/system/dict/data/{dictCode}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/dict/data"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:add")),
    log_option: Some(log_op("字典数据", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/dict/data"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:edit")),
    log_option: Some(log_op("字典数据", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/dict/data/{dictCode}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:remove")),
    log_option: Some(log_op("字典数据", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/dict/data/export"),
  ], RouteMetadata {
    required_perms: Some(perm("system:dict:export")),
    log_option: Some(log_op_no_resp("字典数据", BusinessType::Export)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });

  // 系统配置
  perm_registry::register_group(&[
    ("GET", "/system/config/list"),
    ("GET", "/system/config/{configId}"),
    ("GET", "/system/config/configKey/{configKey}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:config:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/config"),
  ], RouteMetadata {
    required_perms: Some(perm("system:config:add")),
    log_option: Some(log_op("系统配置", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/config"),
  ], RouteMetadata {
    required_perms: Some(perm("system:config:edit")),
    log_option: Some(log_op("系统配置", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/config/{configId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:config:remove")),
    log_option: Some(log_op("系统配置", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/config/refreshCache"),
  ], RouteMetadata {
    required_perms: Some(perm("system:config:remove")),
    log_option: Some(log_op("系统配置", BusinessType::Clean)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/config/export"),
  ], RouteMetadata {
    required_perms: Some(perm("system:config:export")),
    log_option: Some(log_op_no_resp("系统配置", BusinessType::Export)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });

  // 通知公告
  perm_registry::register_group(&[
    ("GET", "/system/notice/list"),
    ("GET", "/system/notice/{noticeId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notice:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/notice"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notice:add")),
    log_option: Some(log_op("通知公告", BusinessType::Insert)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/notice"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notice:edit")),
    log_option: Some(log_op("通知公告", BusinessType::Update)),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/notice/{noticeId}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notice:remove")),
    log_option: Some(log_op("通知公告", BusinessType::Delete)),
    ..Default::default()
  });

  // 通用上传
  perm_registry::register_group(&[
    ("POST", "/common/upload"),
    ("POST", "/common/uploads"),
  ], RouteMetadata {
    required_perms: Some(perm("common:upload:upload")),
    log_option: Some(log_op("文件上传", BusinessType::Other)),
    ..Default::default()
  });

  // ==================== mod_monitor ====================
  perm_registry::register_group(&[("POST", "/monitor/frontend/events"), ("OPTIONS", "/monitor/frontend/events")], public());
  perm_registry::register_group(&[("GET", "/monitor/frontend/config"),("GET", "/monitor/frontend/summary"),("GET", "/monitor/frontend/events"),("GET", "/monitor/frontend/alerts")], RouteMetadata { required_perms: Some(perm("monitor:frontend:list")), ..Default::default() });
  perm_registry::register_group(&[("PUT", "/monitor/frontend/config")], RouteMetadata { required_perms: Some(perm("monitor:frontend:edit")), ..Default::default() });
  // 操作日志
  perm_registry::register_group(&[
    ("GET", "/monitor/operlog/list"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:operlog:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/monitor/operlog/clean"),
    ("DELETE", "/monitor/operlog/{operIds}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:operlog:remove")),
    log_option: Some(log_op("操作日志", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/monitor/operlog/export"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:operlog:export")),
    log_option: Some(log_op_no_resp("操作日志", BusinessType::Export)),
    ..Default::default()
  });

  // 登录日志
  perm_registry::register_group(&[
    ("GET", "/monitor/logininfor/list"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:logininfor:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/monitor/logininfor/clean"),
    ("DELETE", "/monitor/logininfor/{infoIds}"),
    ("GET", "/monitor/logininfor/unlock/{userName}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:logininfor:remove")),
    log_option: Some(log_op("登录日志", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/monitor/logininfor/export"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:logininfor:export")),
    log_option: Some(log_op_no_resp("登录日志", BusinessType::Export)),
    ..Default::default()
  });

  // 在线用户
  perm_registry::register_group(&[
    ("GET", "/monitor/online/list"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:online:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/monitor/online/{tokenId}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:online:forceLogout")),
    log_option: Some(log_op("在线用户", BusinessType::Other)),
    ..Default::default()
  });

  // 定时任务
  perm_registry::register_group(&[
    ("GET", "/monitor/job/list"),
    ("GET", "/monitor/job/{jobId}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/monitor/job"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:add")),
    log_option: Some(log_op("定时任务", BusinessType::Insert)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/monitor/job"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:edit")),
    log_option: Some(log_op("定时任务", BusinessType::Update)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/monitor/job/{jobId}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:remove")),
    log_option: Some(log_op("定时任务", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/monitor/job/changeStatus"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:changeStatus")),
    log_option: Some(log_op("定时任务", BusinessType::Update)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/monitor/job/run"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:edit")),
    log_option: Some(log_op("定时任务", BusinessType::Update)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/monitor/job/export"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:export")),
    log_option: Some(log_op_no_resp("定时任务", BusinessType::Export)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/monitor/jobLog/list"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/monitor/jobLog/clean"),
    ("DELETE", "/monitor/jobLog/{jobLogIds}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:remove")),
    log_option: Some(log_op("调度日志", BusinessType::Delete)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/monitor/jobLog/export"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:job:export")),
    log_option: Some(log_op_no_resp("调度日志", BusinessType::Export)),
    ..Default::default()
  });

  // 数据库浏览（required_roles: admin）
  perm_registry::register_group(&[
    ("GET", "/monitor/database/tables"),
    ("GET", "/monitor/database/schema-diff"),
    ("GET", "/monitor/database/size"),
    ("GET", "/monitor/database/columns/{tableName}"),
    ("GET", "/monitor/database/indexes/{tableName}"),
    ("GET", "/monitor/database/data/{tableName}"),
    ("GET", "/monitor/database/create-sql/{tableName}"),
  ], RouteMetadata {
    required_roles: Some(roles(&["admin"], Logical::Or)),
    ..Default::default()
  });

  // 缓存监控
  perm_registry::register_group(&[
    ("GET", "/monitor/cache"),
    ("GET", "/monitor/cache/getNames"),
    ("GET", "/monitor/cache/getKeys/{cacheName}"),
    ("GET", "/monitor/cache/getValue/{cacheName}/{cacheKey}"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:cache:list")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/monitor/cache/clearCacheName/{cacheName}"),
    ("DELETE", "/monitor/cache/clearCacheKey/{cacheKey}"),
    ("DELETE", "/monitor/cache/clearCacheAll"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:cache:remove")),
    ..Default::default()
  });

  // Go 内存软上限配置（admin 角色）
  perm_registry::register_group(&[
    ("GET", "/monitor/go_memory/config"),
  ], RouteMetadata {
    required_roles: Some(roles(&["admin"], Logical::Or)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/monitor/go_memory/config"),
  ], RouteMetadata {
    required_roles: Some(roles(&["admin"], Logical::Or)),
    log_option: Some(log_op("Go 内存软上限", BusinessType::Update)),
    ..Default::default()
  });

  // 仪表板
  perm_registry::register_group(&[
    ("GET", "/monitor/dashboard"),
    ("GET", "/monitor/dashboard/stream"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:dashboard:query")),
    ..Default::default()
  });

  // 诊断（required_roles: admin）
  perm_registry::register_group(&[
    ("GET", "/monitor/diagnostics/report"),
    ("GET", "/monitor/diagnostics/realtime"),
    ("GET", "/monitor/diagnostics/cpu-profile"),
    ("GET", "/monitor/diagnostics/diag-key"),
    ("POST", "/monitor/diagnostics/diag-key/regenerate"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:diagnostics:list")),
    required_roles: Some(roles(&["admin"], Logical::Or)),
    ..Default::default()
  });

  // Worker 监控
  perm_registry::register_group(&[
    ("GET", "/monitor/dashboard/worker-stream"),
    ("GET", "/monitor/worker/list"),
    ("GET", "/monitor/worker/metrics"),
    ("GET", "/monitor/worker/trends"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:resource:list")),
    ..Default::default()
  });

  // 资源监控
  perm_registry::register_group(&[
    ("GET", "/monitor/resource/table-sizes"),
    ("GET", "/monitor/resource/table-sizes/trend"),
    ("GET", "/monitor/resource/redis-memory"),
    ("GET", "/monitor/resource/redis-memory/history"),
  ], RouteMetadata {
    required_perms: Some(perm("monitor:resource:list")),
    ..Default::default()
  });

  // ==================== mod_biz_nav ====================
  perm_registry::register_group(&[
    ("POST", "/nav/categories"),
    ("POST", "/nav/websites"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:nav:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/nav/categories/{id}"),
    ("PUT", "/nav/categories/{id}/sort"),
    ("PUT", "/nav/websites/{id}"),
    ("PUT", "/nav/websites/{id}/sort"),
    ("PUT", "/nav/{type}/{id}/sort"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:nav:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/nav/categories"),
    ("DELETE", "/nav/categories/{id}"),
    ("DELETE", "/nav/websites"),
    ("DELETE", "/nav/websites/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:nav:remove")),
    ..Default::default()
  });

  // ==================== mod_biz_isay ====================
  perm_registry::register_group(&[
    ("GET", "/isay/list"),
    ("GET", "/isay/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:isay:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/isay"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:isay:add")),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/isay"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:isay:edit")),
    repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/isay/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:isay:remove")),
    ..Default::default()
  });

  // ==================== mod_biz_proxy_pool ====================
  perm_registry::register_group(&[
    ("POST", "/proxy/group"),
    ("POST", "/proxy/tls-profiles"),
    ("POST", "/proxy"),
    ("POST", "/proxy/batch"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:proxy:add")),
    log_option: Some(log_op("代理池管理", BusinessType::Insert)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/proxy/health-check/all"),
    ("POST", "/proxy/batch-check"),
    ("POST", "/proxy/stress-test/stop/{taskId}"),
    ("POST", "/proxy/{id}/health-check"),
    ("POST", "/proxy/{id}/quality-check"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:proxy:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/proxy/stress-test"),
    ("POST", "/proxy/tls-profiles/test"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:proxy:edit")),
    log_option: Some(log_op("代理池管理", BusinessType::Insert)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/proxy/config/health-check"),
    ("PUT", "/proxy/config/transport"),
    ("PUT", "/proxy/group/{id}"),
    ("PUT", "/proxy/tls-profiles/{id}"),
    ("PUT", "/proxy/{id}"),
    ("PUT", "/proxy/{id}/groups"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:proxy:edit")),
    log_option: Some(log_op("代理池管理", BusinessType::Update)),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/proxy/batch/{ids}"),
    ("DELETE", "/proxy/group/{id}"),
    ("DELETE", "/proxy/tls-profiles/{id}"),
    ("DELETE", "/proxy/{id}"),
    ("DELETE", "/proxy/{id}/health-history"),
  ], RouteMetadata {
    required_perms: Some(perm("biz:proxy:remove")),
    log_option: Some(log_op("代理池管理", BusinessType::Delete)),
    ..Default::default()
  });

  // ==================== mod_base_tenant ====================
  perm_registry::register_group(&[
    ("GET", "/system/tenant/list"),
    ("GET", "/system/tenant/{id}"),
    ("GET", "/system/tenant-package/list"),
    ("GET", "/system/tenant-package/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:tenant:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/tenant"),
    ("POST", "/system/tenant-package"),
  ], RouteMetadata {
    required_perms: Some(perm("system:tenant:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/tenant"),
    ("PUT", "/system/tenant-package"),
  ], RouteMetadata {
    required_perms: Some(perm("system:tenant:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/tenant/{id}"),
    ("DELETE", "/system/tenant-package/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:tenant:remove")),
    ..Default::default()
  });

  // ==================== mod_base_gen ====================
  perm_registry::register_group(&[
    ("GET", "/tool/gen/list"),
    ("GET", "/tool/gen/db/list"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:list")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/tool/gen/{tableId}"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/tool/gen/preview/{tableId}"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:preview")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/tool/gen/genCode/{tableName}"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:code")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/tool/gen/synchDb/{tableName}"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/tool/gen/importTable"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:import")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/tool/gen"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/tool/gen/{tableId}"),
  ], RouteMetadata {
    required_perms: Some(perm("tool:gen:remove")),
    ..Default::default()
  });

  // ==================== mod_base_sensitive_word ====================
  perm_registry::register_group(&[
    ("GET", "/system/sensitive-word/list"),
    ("GET", "/system/sensitive-word/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sensitive-word:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/sensitive-word"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sensitive-word:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/sensitive-word"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sensitive-word:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/sensitive-word/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sensitive-word:remove")),
    ..Default::default()
  });

  // ==================== mod_base_mail ====================
  // 账号
  perm_registry::register_group(&[
    ("GET", "/system/mail/account/list"),
    ("GET", "/system/mail/account/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-account:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/mail/account"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-account:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/mail/account"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-account:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/mail/account/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-account:remove")),
    ..Default::default()
  });
  // 模板
  perm_registry::register_group(&[
    ("GET", "/system/mail/template/list"),
    ("GET", "/system/mail/template/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-template:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/mail/template"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-template:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/mail/template"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-template:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/mail/template/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-template:remove")),
    ..Default::default()
  });
  // 日志 / 发送
  perm_registry::register_group(&[
    ("GET", "/system/mail/log/list"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-log:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/mail/send-test"),
  ], RouteMetadata {
    required_perms: Some(perm("system:mail-template:edit")),
    ..Default::default()
  });

  // ==================== mod_base_sms ====================
  // 渠道
  perm_registry::register_group(&[
    ("GET", "/system/sms/channel/list"),
    ("GET", "/system/sms/channel/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-channel:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/sms/channel"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-channel:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/sms/channel"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-channel:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/sms/channel/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-channel:remove")),
    ..Default::default()
  });
  // 模板
  perm_registry::register_group(&[
    ("GET", "/system/sms/template/list"),
    ("GET", "/system/sms/template/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-template:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/sms/template"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-template:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/sms/template"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-template:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/sms/template/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-template:remove")),
    ..Default::default()
  });
  // 日志 / 发送
  perm_registry::register_group(&[
    ("GET", "/system/sms/log/list"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-log:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/sms/send-test"),
  ], RouteMetadata {
    required_perms: Some(perm("system:sms-template:edit")),
    ..Default::default()
  });

  // ==================== mod_base_social ====================
  perm_registry::register_group(&[
    ("GET", "/system/social/client/list"),
    ("GET", "/system/social/client/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:social-client:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/social/client"),
  ], RouteMetadata {
    required_perms: Some(perm("system:social-client:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/social/client"),
  ], RouteMetadata {
    required_perms: Some(perm("system:social-client:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/social/client/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:social-client:remove")),
    ..Default::default()
  });

  // ==================== mod_base_notify ====================
  perm_registry::register_group(&[
    ("GET", "/system/notify/template/list"),
    ("GET", "/system/notify/template/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notify-template:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/notify/template"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notify-template:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/system/notify/template"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notify-template:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/system/notify/template/{id}"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notify-template:remove")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/system/notify/send-test"),
  ], RouteMetadata {
    required_perms: Some(perm("system:notify-template:edit")),
    ..Default::default()
  });

  // ==================== mod_base_file ====================
  perm_registry::register_group(&[
    ("POST", "/infra/file/upload"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/infra/file/download/{id}"),
    ("GET", "/infra/file/list"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/infra/file/{ids}"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file:remove")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/infra/file/config/list"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file-config:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("POST", "/infra/file/config"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file-config:add")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/infra/file/config"),
    ("PUT", "/infra/file/config/{id}/master"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file-config:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/infra/file/config/{ids}"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:file-config:remove")),
    ..Default::default()
  });

  // ==================== mod_base_api_log ====================
  perm_registry::register_group(&[
    ("GET", "/infra/api-log/access/list"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:api-access-log:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("GET", "/infra/api-log/error/list"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:api-error-log:query")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("PUT", "/infra/api-log/error/{id}/process"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:api-error-log:edit")),
    ..Default::default()
  });
  perm_registry::register_group(&[
    ("DELETE", "/infra/api-log/access/clean"),
  ], RouteMetadata {
    required_perms: Some(perm("infra:api-access-log:remove")),
    ..Default::default()
  });

  // ==================== 公开路由（在 admin_routes scope 内但标记 is_public） ====================
  perm_registry::register_group(&[
    ("GET", "/proxy/stress-test/stream/{taskId}"),
  ], RouteMetadata {
    is_public: true,
    ..Default::default()
  });
}
