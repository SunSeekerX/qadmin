Rails.application.routes.draw do
  # 全局前缀对齐 API_GLOBAL_PREFIX（与 NestJS 部署一致）。空前缀时退化为根挂载
  prefix = Env.api_global_prefix.to_s.sub(%r{\A/}, '')
  scope path: prefix do
    post 'monitor/frontend/events', to: 'frontend_observability#ingest'
    options 'monitor/frontend/events', to: 'frontend_observability#preflight'
    get 'monitor/frontend/events', to: 'frontend_observability#events'
    get 'monitor/frontend/config', to: 'frontend_observability#get_config'
    put 'monitor/frontend/config', to: 'frontend_observability#save_config'
    get 'monitor/frontend/summary', to: 'frontend_observability#summary'
    get 'monitor/frontend/alerts', to: 'frontend_observability#alerts'
    get  'captchaImage',           to: 'login#captcha_image'
    get  'check-captcha-required', to: 'login#check_captcha_required'
    post 'login',                  to: 'login#login'
    post 'logout',                 to: 'login#logout'
    post 'session/heartbeat',      to: 'login#session_heartbeat'
    get  'getInfo',                to: 'login#get_info'
    get  'getRouters',             to: 'login#get_routers'

    # ========== 用户管理 ==========
    get    'system/user/list',            to: 'user#list'
    get    'system/user/authRole/:userId', to: 'user#auth_role'
    put    'system/user/authRole',        to: 'user#update_auth_role'
    put    'system/user/resetPwd',        to: 'user#reset_pwd'
    put    'system/user/changeStatus',    to: 'user#change_status'
    get    'system/user/pref/pagination', to: 'user#pagination_pref'
    put    'system/user/pref/pagination', to: 'user#update_pagination_pref'
    get    'system/user/profile',         to: 'user#profile'
    put    'system/user/profile',         to: 'user#update_profile'
    put    'system/user/profile/updatePwd', to: 'user#update_pwd'
    post   'system/user/profile/avatar',  to: 'user#avatar'
    get    'system/user',                 to: 'user#options'
    post   'system/user',                 to: 'user#create'
    put    'system/user',                 to: 'user#update'
    get    'system/user/:userId',         to: 'user#show'
    delete 'system/user/:userIds',        to: 'user#destroy'

    # ========== 角色管理 ==========
    get    'system/role/list',                  to: 'role#list'
    get    'system/role/authUser/allocatedList',   to: 'role#allocated_list'
    get    'system/role/authUser/unallocatedList', to: 'role#unallocated_list'
    put    'system/role/authUser/cancelAll',    to: 'role#cancel_all'
    put    'system/role/authUser/cancel',       to: 'role#cancel'
    put    'system/role/authUser/selectAll',    to: 'role#select_all'
    put    'system/role/dataScope',             to: 'role#data_scope'
    put    'system/role/changeStatus',          to: 'role#change_status'
    post   'system/role',                       to: 'role#create'
    put    'system/role',                       to: 'role#update'
    get    'system/role/:roleId',               to: 'role#show'
    delete 'system/role/:roleIds',              to: 'role#destroy'

    # ========== 菜单管理 ==========
    get    'system/menu/list',                     to: 'menu#list'
    get    'system/menu/treeselect',               to: 'menu#treeselect'
    get    'system/menu/roleMenuTreeselect/:roleId', to: 'menu#role_menu_treeselect'
    get    'system/menu/list/exclude/:menuId',     to: 'menu#out_list'
    post   'system/menu',                          to: 'menu#create'
    put    'system/menu',                          to: 'menu#update'
    get    'system/menu/:menuId',                  to: 'menu#show'
    delete 'system/menu/:menuId',                  to: 'menu#destroy'

    # ========== 部门管理 ==========
    get    'system/dept/list',                     to: 'dept#list'
    get    'system/dept/treeselect',               to: 'dept#treeselect'
    get    'system/dept/roleDeptTreeselect/:roleId', to: 'dept#role_dept_treeselect'
    get    'system/dept/list/exclude/:deptId',     to: 'dept#out_list'
    post   'system/dept',                          to: 'dept#create'
    put    'system/dept',                          to: 'dept#update'
    get    'system/dept/:deptId',                  to: 'dept#show'
    delete 'system/dept/:deptId',                  to: 'dept#destroy'

    # ========== 参数设置 ==========
    get    'system/config/list',               to: 'config#list'
    delete 'system/config/refreshCache',       to: 'config#refresh_cache'
    get    'system/config/configKey/:configKey', to: 'config#one_by_config_key', constraints: { configKey: %r{[^/]+} }
    post   'system/config',                    to: 'config#create'
    put    'system/config',                    to: 'config#update'
    get    'system/config/:configId',          to: 'config#show'
    delete 'system/config/:configIds',         to: 'config#destroy'

    # ========== 字典管理 ==========
    post   'system/dict/type',                 to: 'dict#add_type'
    get    'system/dict/type/list',            to: 'dict#type_list'
    delete 'system/dict/type/refreshCache',    to: 'dict#refresh_cache'
    get    'system/dict/type/optionselect',    to: 'dict#option_select'
    put    'system/dict/type',                 to: 'dict#update_type'
    get    'system/dict/type/:typeId',         to: 'dict#one_type'
    delete 'system/dict/type/:typeIds',        to: 'dict#delete_type'
    get    'system/dict/data/type/:dictType',  to: 'dict#data_by_type'
    get    'system/dict/data/list',            to: 'dict#data_list'
    post   'system/dict/data',                 to: 'dict#add_data'
    put    'system/dict/data',                 to: 'dict#update_data'
    get    'system/dict/data/:dictCode',       to: 'dict#one_data'
    delete 'system/dict/data/:dictDatas',      to: 'dict#delete_data'

    # ========== 岗位管理 ==========
    get    'system/post/list',                 to: 'post#list'
    post   'system/post',                      to: 'post#create'
    put    'system/post',                      to: 'post#update'
    get    'system/post/:postId',              to: 'post#show'
    delete 'system/post/:postIds',             to: 'post#destroy'

    # ========== 通知公告 ==========
    get    'system/notice/list',               to: 'notice#list'
    post   'system/notice',                    to: 'notice#create'
    put    'system/notice',                    to: 'notice#update'
    get    'system/notice/:noticeId',          to: 'notice#show'
    delete 'system/notice/:noticeIds',         to: 'notice#destroy'

    # ========== 租户管理 ==========
    get    'system/tenant/simple-list',        to: 'tenant#simple_list'
    get    'system/tenant/get-id-by-website',  to: 'tenant#get_id_by_website'
    get    'system/tenant/get-id-by-name',     to: 'tenant#get_id_by_name'
    post   'system/tenant/register',           to: 'tenant#register'
    get    'system/tenant/list',               to: 'tenant#list'
    post   'system/tenant',                    to: 'tenant#create'
    put    'system/tenant',                    to: 'tenant#update'
    get    'system/tenant/:id',                to: 'tenant#show'
    delete 'system/tenant/:ids',               to: 'tenant#destroy'

    # ========== 租户套餐管理 ==========
    get    'system/tenant-package/enabled-list', to: 'tenant_package#enabled_list'
    get    'system/tenant-package/list',         to: 'tenant_package#list'
    post   'system/tenant-package',              to: 'tenant_package#create'
    put    'system/tenant-package',              to: 'tenant_package#update'
    get    'system/tenant-package/:id',          to: 'tenant_package#show'
    delete 'system/tenant-package/:ids',         to: 'tenant_package#destroy'

    # ========== 国际化 ==========
    get    'system/i18n/langs',                to: 'i18n#langs'
    get    'system/i18n/catalog/:lang',        to: 'i18n#catalog'
    get    'system/i18n/t',                    to: 'i18n#translate'

    # ========== 邮件 ==========
    get    'system/mail/account/list',          to: 'mail#account_list'
    get    'system/mail/account/enabled-list',  to: 'mail#account_enabled_list'
    post   'system/mail/account',               to: 'mail#add_account'
    put    'system/mail/account',               to: 'mail#update_account'
    get    'system/mail/account/:id',           to: 'mail#account_detail'
    delete 'system/mail/account/:ids',          to: 'mail#delete_account'
    get    'system/mail/template/list',         to: 'mail#template_list'
    post   'system/mail/template',              to: 'mail#add_template'
    put    'system/mail/template',              to: 'mail#update_template'
    get    'system/mail/template/:id',          to: 'mail#template_detail'
    delete 'system/mail/template/:ids',         to: 'mail#delete_template'
    get    'system/mail/log/list',              to: 'mail#log_list'
    post   'system/mail/send-test',             to: 'mail#send_test'

    # ========== 短信 ==========
    get    'system/sms/channel/list',           to: 'sms#channel_list'
    get    'system/sms/channel/enabled-list',   to: 'sms#channel_enabled_list'
    post   'system/sms/channel',                to: 'sms#add_channel'
    put    'system/sms/channel',                to: 'sms#update_channel'
    get    'system/sms/channel/:id',            to: 'sms#channel_detail'
    delete 'system/sms/channel/:ids',           to: 'sms#delete_channel'
    get    'system/sms/template/list',          to: 'sms#template_list'
    post   'system/sms/template',               to: 'sms#add_template'
    put    'system/sms/template',               to: 'sms#update_template'
    get    'system/sms/template/:id',           to: 'sms#template_detail'
    delete 'system/sms/template/:ids',          to: 'sms#delete_template'
    get    'system/sms/log/list',               to: 'sms#log_list'
    post   'system/sms/send-test',              to: 'sms#send_test'

    # ========== 站内信 ==========
    get    'system/notify/template/list',        to: 'notify#template_list'
    post   'system/notify/template',             to: 'notify#add_template'
    put    'system/notify/template',             to: 'notify#update_template'
    get    'system/notify/template/:id',         to: 'notify#template_detail'
    delete 'system/notify/template/:ids',        to: 'notify#delete_template'
    post   'system/notify/send-test',            to: 'notify#send_test'
    get    'system/notify/message/my-list',      to: 'notify#my_list'
    get    'system/notify/message/unread-count', to: 'notify#unread_count'
    put    'system/notify/message/read',         to: 'notify#read'
    put    'system/notify/message/read-all',     to: 'notify#read_all'
    delete 'system/notify/message/:ids',         to: 'notify#delete_message'

    # ========== 社交登录 ==========
    get    'system/social/authorize-url',       to: 'social#authorize_url'
    post   'system/social/login',               to: 'social#login'
    post   'system/social/bind',                to: 'social#bind'
    delete 'system/social/unbind/:type',        to: 'social#unbind'
    get    'system/social/my-binds',            to: 'social#my_binds'
    get    'system/social/client/list',         to: 'social#client_list'
    post   'system/social/client',              to: 'social#add_client'
    put    'system/social/client',              to: 'social#update_client'
    get    'system/social/client/:id',          to: 'social#client_detail'
    delete 'system/social/client/:ids',         to: 'social#delete_client'

    # ========== 敏感词 ==========
    get    'system/sensitive-word/list',        to: 'sensitive_word#list'
    post   'system/sensitive-word/test',        to: 'sensitive_word#test'
    post   'system/sensitive-word',             to: 'sensitive_word#create'
    put    'system/sensitive-word',             to: 'sensitive_word#update'
    get    'system/sensitive-word/:id',         to: 'sensitive_word#show'
    delete 'system/sensitive-word/:ids',        to: 'sensitive_word#destroy'

    # ========== 监控：定时任务 ==========
    post   'monitor/job',                       to: 'job#create'
    get    'monitor/job/list',                  to: 'job#list'
    put    'monitor/job/run',                   to: 'job#run'
    put    'monitor/job/changeStatus',          to: 'job#change_status'
    get    'monitor/job/:jobId',                to: 'job#show'
    put    'monitor/job',                        to: 'job#update'
    delete 'monitor/job/:jobIds',               to: 'job#destroy'
    get    'monitor/jobLog/list',               to: 'job#log_list'
    delete 'monitor/jobLog/clean',              to: 'job#clean_log'
    delete 'monitor/jobLog/:jobLogIds',         to: 'job#destroy_log'

    # ========== 监控：在线用户 ==========
    get    'monitor/online/list',               to: 'online#list'
    delete 'monitor/online/:tokenKey',          to: 'online#force_logout', constraints: { tokenKey: %r{[^/]+} }

    # ========== 监控：操作日志 ==========
    get    'monitor/operlog/list',              to: 'log#oper_log_list'
    delete 'monitor/operlog/clean',             to: 'log#clean_oper_log'
    delete 'monitor/operlog/:operLogIds',       to: 'log#delete_oper_log'

    # ========== 监控：登录日志 ==========
    get    'monitor/logininfor/list',           to: 'log#logininfor_list'
    delete 'monitor/logininfor/clean',          to: 'log#clean_logininfor'
    delete 'monitor/logininfor/:logininforIds', to: 'log#delete_logininfor'

    # ========== 监控：Worker 集群 ==========
    get    'monitor/worker/list',               to: 'worker#list'
    get    'monitor/worker/metrics',            to: 'worker#metrics'
    get    'monitor/dashboard/worker-stream',   to: 'worker_stream#show'
    get    'monitor/worker/trends',             to: 'worker#trends'

    # ========== 监控：缓存监控 ==========
    get    'monitor/cache',                          to: 'cache#redis_info'
    get    'monitor/cache/getNames',                 to: 'cache#get_names'
    get    'monitor/cache/getKeys/:cacheName',       to: 'cache#get_keys'
    get    'monitor/cache/getValue/:cacheName/:cacheKey', to: 'cache#get_value'
    delete 'monitor/cache/clearCacheName/:cacheName', to: 'cache#clear_cache_name'
    delete 'monitor/cache/clearCacheKey/:cacheKey',  to: 'cache#clear_cache_key', constraints: { cacheKey: %r{[^/]+} }
    delete 'monitor/cache/clearCacheAll',            to: 'cache#clear_cache_all'

    # ========== 监控：服务监控 ==========
    get    'monitor/server',                    to: 'server#data'

    # ========== 监控：仪表盘 ==========
    get    'monitor/dashboard',                 to: 'dashboard#index'

    # ========== 监控：数据库自省（锁超管 admin）==========
    get    'monitor/database/tables',               to: 'database#tables'
    get    'monitor/database/columns/:tableName',   to: 'database#columns'
    get    'monitor/database/indexes/:tableName',   to: 'database#indexes'
    get    'monitor/database/data/:tableName',      to: 'database#data'
    get    'monitor/database/create-sql/:tableName', to: 'database#create_sql'

    # ========== 监控：ClickHouse（弱依赖）==========
    get    'monitor/clickhouse/tables',                to: 'clickhouse#tables'
    get    'monitor/clickhouse/columns/:tableName',    to: 'clickhouse#columns'
    get    'monitor/clickhouse/data/:tableName',       to: 'clickhouse#data'
    get    'monitor/clickhouse/create-sql/:tableName', to: 'clickhouse#create_sql'
    get    'monitor/clickhouse/ddl-content',           to: 'clickhouse#ddl_content'
    get    'monitor/clickhouse/schema-snapshot',        to: 'clickhouse#schema_snapshot'

    # ========== 监控：性能诊断（管理端）==========
    get    'monitor/diagnostics/cpu-profile',         to: 'diagnostics#cpu_profile'
    get    'monitor/diagnostics/workers',             to: 'diagnostics#workers'
    get    'monitor/diagnostics/realtime',            to: 'diagnostics#realtime'
    get    'monitor/diagnostics/report',              to: 'diagnostics#report'
    get    'monitor/diagnostics/diag-key',            to: 'diagnostics#diag_key'
    post   'monitor/diagnostics/diag-key/regenerate', to: 'diagnostics#regenerate_diag_key'

    # ========== 监控：性能诊断（AI 公开通道，X-Diag-Key 鉴权）==========
    get    'monitor/diag/index',                to: 'diag#index'
    get    'monitor/diag/report',               to: 'diag#report'
    get    'monitor/diag/realtime',             to: 'diag#realtime'

    # ========== 监控：资源监控 ==========
    get    'monitor/resource/table-sizes',         to: 'resource#table_sizes'
    get    'monitor/resource/table-sizes/trend',   to: 'resource#table_size_trend'
    get    'monitor/resource/redis-memory',        to: 'resource#redis_memory'
    get    'monitor/resource/redis-memory/history', to: 'resource#redis_memory_history'

    # ========== 通用文件上传（本地落盘，返回 /upload 路径）==========
    post   'common/upload',                     to: 'common#upload'
    post   'common/uploads',                    to: 'common#uploads'

    # ========== 代码生成（静态段须在 catch-all :tableId 前）==========
    get    'tool/gen/list',                     to: 'gen#list'
    get    'tool/gen/db/list',                  to: 'gen#db_list'
    get    'tool/gen/batchGenCode',             to: 'gen#batch_gen_code'
    get    'tool/gen/preview/:tableId',         to: 'gen#preview'
    get    'tool/gen/genCode/:tableName',       to: 'gen#gen_code'
    get    'tool/gen/synchDb/:tableName',       to: 'gen#synch_db'
    post   'tool/gen/importTable',              to: 'gen#import_table'
    put    'tool/gen',                          to: 'gen#update'
    get    'tool/gen/:tableId',                 to: 'gen#show'
    delete 'tool/gen/:tableIds',                to: 'gen#destroy'

    # ========== 基础设施：文件管理（config 静态段须在通用 :ids 前）==========
    post   'infra/file/upload',                 to: 'file#upload'
    get    'infra/file/download/:id',           to: 'file#download'
    get    'infra/file/config/list',            to: 'file#config_list'
    post   'infra/file/config',                 to: 'file#add_config'
    put    'infra/file/config',                 to: 'file#update_config'
    put    'infra/file/config/:id/master',      to: 'file#set_master'
    delete 'infra/file/config/:ids',            to: 'file#delete_config'
    get    'infra/file/list',                   to: 'file#list'
    delete 'infra/file/:ids',                   to: 'file#destroy'

    # ========== 基础设施：API 日志 ==========
    get    'infra/api-log/access/list',         to: 'api_log#access_list'
    get    'infra/api-log/error/list',          to: 'api_log#error_list'
    put    'infra/api-log/error/:id/process',   to: 'api_log#process_error'
    delete 'infra/api-log/access/clean',        to: 'api_log#clean_access'

    # ========== 导航管理（biz:nav:*；data 公开；静态段须在 :id 前）==========
    get    'nav/data',                          to: 'nav#data'
    get    'nav/categories',                    to: 'nav#categories'
    post   'nav/categories',                    to: 'nav#category_create'
    delete 'nav/categories',                    to: 'nav#category_bulk_destroy'
    get    'nav/categories/:categoryId/websites/paging', to: 'nav#websites_by_category_paging'
    get    'nav/categories/:categoryId/websites', to: 'nav#websites_by_category'
    get    'nav/categories/:id',                to: 'nav#category_show'
    put    'nav/categories/:id',                to: 'nav#category_update'
    delete 'nav/categories/:id',                to: 'nav#category_destroy'
    get    'nav/websites',                      to: 'nav#websites'
    post   'nav/websites',                      to: 'nav#website_create'
    delete 'nav/websites',                      to: 'nav#website_bulk_destroy'
    get    'nav/websites/:id',                  to: 'nav#website_show'
    put    'nav/websites/:id',                  to: 'nav#website_update'
    delete 'nav/websites/:id',                  to: 'nav#website_destroy'
    get    'nav/check-url',                     to: 'nav#check_url'
    get    'nav/favicon',                       to: 'nav#favicon'
    put    'nav/:type/:id/sort',                to: 'nav#update_sort'

    # ========== 随言（biz:isay:*；public 公开；静态段须在 :id 前）==========
    post   'isay',                              to: 'isay#create'
    get    'isay/public',                       to: 'isay#public_list'
    get    'isay/list',                         to: 'isay#list'
    put    'isay',                              to: 'isay#update'
    get    'isay/:id',                          to: 'isay#show'
    delete 'isay/:ids',                         to: 'isay#destroy'

    # ========== 代理池（biz:proxy:*；固定路径须在 :id 前）==========
    get    'proxy/init',                        to: 'proxy#init'
    get    'proxy/route-stats',                 to: 'proxy#route_stats'
    get    'proxy/list',                        to: 'proxy#list'
    delete 'proxy/batch/:ids',                  to: 'proxy#delete_many', constraints: { ids: %r{[^/]+} }
    post   'proxy/health-check/all',            to: 'proxy#health_check_all'
    post   'proxy/batch-check',                 to: 'proxy#batch_check'
    # 压测（固定路径须在 :id 前）；SSE 流走 ProxyStreamController(Live，公开+ticket)
    post   'proxy/stress-test',                 to: 'proxy#stress_test_start'
    get    'proxy/stress-test/stream/:taskId',  to: 'proxy_stream#stress_test_stream'
    post   'proxy/stress-test/stop/:taskId',    to: 'proxy#stress_test_stop'
    get    'proxy/stress-test/tasks',           to: 'proxy#stress_test_tasks'
    get    'proxy/stress-test/targets',         to: 'proxy#stress_test_targets'
    # ClickHouse 统计（固定路径须在 :id 前；弱依赖 503）
    get    'proxy/stats/dashboard',             to: 'proxy#stats_dashboard'
    get    'proxy/stats/switch-logs',           to: 'proxy#stats_switch_logs'
    # TLS 指纹配置（固定路径须在 :id 前）
    get    'proxy/tls-profiles/list',           to: 'proxy#tls_profiles_list'
    get    'proxy/tls-profiles/:id',            to: 'proxy#tls_profile_show', constraints: { id: /\d+/ }
    post   'proxy/tls-profiles',                to: 'proxy#tls_profile_create'
    put    'proxy/tls-profiles/:id',            to: 'proxy#tls_profile_update', constraints: { id: /\d+/ }
    delete 'proxy/tls-profiles/:id',            to: 'proxy#tls_profile_destroy', constraints: { id: /\d+/ }
    post   'proxy/tls-profiles/test',           to: 'proxy#tls_profile_test'
    get    'proxy/config/health-check',         to: 'proxy#get_health_check_config'
    put    'proxy/config/health-check',         to: 'proxy#update_health_check_config'
    get    'proxy/config/transport',            to: 'proxy#get_transport_config'
    put    'proxy/config/transport',            to: 'proxy#update_transport_config'
    get    'proxy/group/list',                  to: 'proxy#list_groups'
    post   'proxy/group',                       to: 'proxy#create_group'
    put    'proxy/group/:id',                   to: 'proxy#update_group'
    delete 'proxy/group/:id',                   to: 'proxy#delete_group'
    post   'proxy/groups/batch',                to: 'proxy#proxies_groups'
    post   'proxy/batch',                       to: 'proxy#create_many'
    get    'proxy/:id/context-stats',           to: 'proxy#context_stats'
    get    'proxy/:id/latency-trend',           to: 'proxy#latency_trend'
    get    'proxy/:id/context-history',         to: 'proxy#context_history'
    get    'proxy/:id/health-history',          to: 'proxy#health_history'
    delete 'proxy/:id/health-history',          to: 'proxy#clear_health_history'
    post   'proxy/:id/health-check',          to: 'proxy#health_check'
    post   'proxy/:id/quality-check',         to: 'proxy#quality_check'
    get    'proxy/:id/groups',                  to: 'proxy#proxy_groups'
    put    'proxy/:id/groups',                  to: 'proxy#set_proxy_groups'
    get    'proxy/:id',                         to: 'proxy#show'
    post   'proxy',                             to: 'proxy#create'
    put    'proxy/:id',                         to: 'proxy#update'
    delete 'proxy/:id',                         to: 'proxy#destroy'
  end

  # 兜底：未匹配路由/错误方法 -> {code:404, msg:"Cannot <METHOD> <path>"} + HTTP 404（对齐 NestJS 默认 404）
  match '*unmatched', to: 'application#route_not_found', via: :all
end
