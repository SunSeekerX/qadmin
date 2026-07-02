// Storage Schema Registry —— server_admin_ui 全部浏览器 storage key 集中登记(注册表层)
// 落盘 key = qadmin: + name(引擎自动加前缀)；业务只认这里导出的描述符，杜绝裸字符串 key
// localStorage 按 origin(含端口)隔离 + qadmin: 前缀，多实例(qadmin/llysc 等)互不串号
//
// 描述符字段:
// name      逻辑名(不含 qadmin: 前缀); area 缺省=local(省略不写), session 显式标注
// ttl       存活秒数, 缺省=永久; version schema 版本, 旧值/不符自动失效(或走 migrate)
// encrypt   true=混淆后再过 encrypt 钩子(引擎默认已 Base64/XOR 混淆)

// ========== TTL 常量(秒) ==========

export const StorageTTL = { MIN_5: 300, HOUR: 3_600, DAY: 86_400, WEEK: 604_800, MONTH: 2_592_000 }

// ========== 认证 ==========

export const AuthKeys = {
  // string: 管理后台 JWT token(经 Authorization 头发送, 仅客户端存储)
  token: { name: 'auth:token' },
}

// ========== 系统 / 后台布局 ==========

export const SysKeys = {
  // JSON: 后台布局设置(store/modules/settings.js)
  layoutSetting: { name: 'sys:layout_setting' },
  // JSON[]: 侧栏展开的菜单(Sidebar)
  sidebarOpened: { name: 'sys:sidebar_opened' },
  // boolean: 侧栏折叠状态(app store)
  sidebarStatus: { name: 'sys:sidebar_status' },
  // string: 组件尺寸 large/default/small
  size: { name: 'sys:size' },
  // string: dashboard worker tab(dashboard.vue)
  dashboardWorkerTab: { name: 'sys:dashboard_worker_tab' },
  // string|number: 多租户当前 tenantId
  tenantId: { name: 'sys:tenant_id' },
  // string: 当前选择的后端(nest/go/rust/php), backend_config.js 多后端切换
  backendChoice: { name: 'sys:backend_choice' },
  // string: 自定义后端地址(优先于 backendChoice), 空则用内置选项
  backendCustomUrl: { name: 'sys:backend_custom_url' },
}

// ========== 登录(记住密码, 30 天) ==========

export const LoginKeys = {
  // string: 记住的用户名
  rememberUsername: { name: 'login:remember_username', ttl: StorageTTL.MONTH },
  // string: 记住的密码(jsencrypt RSA 加密后再经引擎混淆)
  rememberPassword: { name: 'login:remember_password', ttl: StorageTTL.MONTH },
  // boolean: 记住密码开关
  rememberMe: { name: 'login:remember_me', ttl: StorageTTL.MONTH },
}

// ========== 代理池(proxy_pool) ==========

export const ProxyPoolKeys = {
  // string: 代理池页当前激活的 tab(proxies/groups/stats/switch_logs/tls_fingerprint)
  activeTab: { name: 'proxy_pool:active_tab' },
}
