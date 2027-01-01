// src/libs/http_api.js — 框架级接口统一出口（对齐 llysc：单文件 + 箭头函数 + 大写 method）
// 业务模块接口请就地放在各自 views 目录的 http_api.js
import request from '@/admin/libs/request.js'
import { parseStrEmpty } from '@/admin/libs/utils.js'

export const getGoMemoryConfigApi = () => request({ url: '/monitor/go_memory/config', method: 'GET' }).catch(() => null)
export const saveGoMemoryConfigApi = (data) => request({ url: '/monitor/go_memory/config', method: 'PUT', data }).catch(() => null)
export const getMonWorkerMetricsApi = () => request({ url: '/monitor/worker/metrics', method: 'GET' }).catch(() => null)

// ========== 登录 / 认证 ==========
export const login = (username, password, code, uuid, tenantId) =>
  request({ url: '/login', method: 'POST', headers: { isToken: false, 'tenant-id': tenantId }, data: { username, password, code, uuid, tenantId } })
export const getTenantSimpleList = () => request({ url: '/system/tenant/simple-list', method: 'GET', headers: { isToken: false } })
export const getTenantIdByWebsite = (website) => request({ url: '/system/tenant/get-id-by-website', method: 'GET', headers: { isToken: false }, params: { website } })
export const register = (data) => request({
  url: '/system/tenant/register',
  method: 'POST',
  headers: { isToken: false },
  data: {
    name: data.name,
    username: data.username,
    password: data.password,
    code: data.code,
    uuid: data.uuid,
    contactName: data.contactName,
    contactMobile: data.contactMobile,
  },
})
export const getInfo = () => request({ url: '/getInfo', method: 'GET' })
export const logout = () => request({ url: '/logout', method: 'POST' })
export const sessionHeartbeat = () =>
  request({ url: '/session/heartbeat', method: 'POST', silent: true, background: true, skipRelogin: true, reportError: false })
export const getCodeImg = (scene) => request({ url: '/captchaImage', method: 'GET', headers: { isToken: false }, params: scene ? { scene } : undefined, timeout: 20000 })
export const checkCaptchaRequired = () => request({ url: '/check-captcha-required', method: 'GET', headers: { isToken: false } })
export const getRouters = () => request({ url: '/getRouters', method: 'GET' })

// ========== 监控-仪表盘 ==========
// 仪表盘全量数据（server+mysql+redis+process+cluster 单接口聚合）
export const getDashboardApi = (config) => request({ url: '/monitor/dashboard', method: 'GET', ...config })

// ========== 监控-数据库浏览 ==========
export const getDbTablesApi = () => request({ url: '/monitor/database/tables', method: 'GET' })
export const getDbColumnsApi = (tableName) => request({ url: `/monitor/database/columns/${tableName}`, method: 'GET' })
export const getDbIndexesApi = (tableName) => request({ url: `/monitor/database/indexes/${tableName}`, method: 'GET' })
export const getDbDataApi = (tableName, params) => request({ url: `/monitor/database/data/${tableName}`, method: 'GET', params })
export const getDbCreateSqlApi = (tableName) => request({ url: `/monitor/database/create-sql/${tableName}`, method: 'GET' })
// 结构漂移：实体声明态 vs 库实际态的差异（只读，遍历全部 entity + information_schema，耗时略高）
export const getDbSchemaDiffApi = () => request({ url: '/monitor/database/schema-diff', method: 'GET', timeout: 30000 })

// ========== 监控-资源 ==========
export const getMonTableSizeTrendApi = (tableName, days) => request({ url: '/monitor/resource/table-sizes/trend', method: 'GET', params: { tableName, days } })
export const getMonRedisMemoryApi = () => request({ url: '/monitor/resource/redis-memory', method: 'GET' })
export const getMonRedisMemoryHistoryApi = (limit) => request({ url: '/monitor/resource/redis-memory/history', method: 'GET', params: { limit } })

// ========== 监控-性能诊断 ==========
export const runMonCpuProfileApi = (params) => request({ url: '/monitor/diagnostics/cpu-profile', method: 'GET', params, timeout: (Number(params?.seconds) || 10) * 1000 + 20000 })
export const getMonRealtimeStatsApi = () => request({ url: '/monitor/diagnostics/realtime', method: 'GET', timeout: 10000 })
export const getMonDiagKeyApi = () => request({ url: '/monitor/diagnostics/diag-key', method: 'GET' })
export const regenerateMonDiagKeyApi = () => request({ url: '/monitor/diagnostics/diag-key/regenerate', method: 'POST' })
export const getMonDiagWorkersApi = () => request({ url: '/monitor/diagnostics/workers', method: 'GET' })

// ========== 监控-缓存 ==========
export const getCache = () => request({ url: '/monitor/cache', method: 'GET' })
export const listCacheName = () => request({ url: '/monitor/cache/getNames', method: 'GET' })
export const listCacheKey = (cacheName) => request({ url: `/monitor/cache/getKeys/${cacheName}`, method: 'GET' })
export const getCacheValue = (cacheName, cacheKey) => request({ url: `/monitor/cache/getValue/${cacheName}/${cacheKey}`, method: 'GET' })
export const clearCacheName = (cacheName) => request({ url: `/monitor/cache/clearCacheName/${cacheName}`, method: 'DELETE' })
export const clearCacheKey = (cacheKey) => request({ url: `/monitor/cache/clearCacheKey/${cacheKey}`, method: 'DELETE' })
export const clearCacheAll = () => request({ url: '/monitor/cache/clearCacheAll', method: 'DELETE' })

// ========== 监控-定时任务 ==========
export const listJob = (params) => request({ url: '/monitor/job/list', method: 'GET', params })
export const getJob = (jobId) => request({ url: `/monitor/job/${jobId}`, method: 'GET' })
export const addJob = (data) => request({ url: '/monitor/job', method: 'POST', data })
export const updateJob = (data) => request({ url: '/monitor/job', method: 'PUT', data })
export const delJob = (jobId) => request({ url: `/monitor/job/${jobId}`, method: 'DELETE' })
export const changeJobStatus = (jobId, status) => request({ url: '/monitor/job/changeStatus', method: 'PUT', data: { jobId, status } })
export const runJob = (jobId, jobGroup, config = {}) =>
  request({ url: '/monitor/job/run', method: 'PUT', data: { jobId, jobGroup }, timeout: 30000, ...config })

// ========== 监控-调度日志 ==========
export const listJobLog = (params) => request({ url: '/monitor/jobLog/list', method: 'GET', params })
export const delJobLog = (jobLogId) => request({ url: `/monitor/jobLog/${jobLogId}`, method: 'DELETE' })
export const cleanJobLog = () => request({ url: '/monitor/jobLog/clean', method: 'DELETE' })

// ========== 监控-登录日志 ==========
export const listLogininfor = (params) => request({ url: '/monitor/logininfor/list', method: 'GET', params })
export const delLogininfor = (infoId) => request({ url: `/monitor/logininfor/${infoId}`, method: 'DELETE' })
export const cleanLogininfor = () => request({ url: '/monitor/logininfor/clean', method: 'DELETE' })

// ========== 监控-在线用户 ==========
export const listOnline = (params) => request({ url: '/monitor/online/list', method: 'GET', params })
export const forceLogout = (tokenId) => request({ url: `/monitor/online/${tokenId}`, method: 'DELETE' })

// ========== 监控-操作日志 ==========
export const listOperlog = (params) => request({ url: '/monitor/operlog/list', method: 'GET', params })
export const delOperlog = (operId) => request({ url: `/monitor/operlog/${operId}`, method: 'DELETE' })
export const cleanOperlog = () => request({ url: '/monitor/operlog/clean', method: 'DELETE' })

// ========== 系统-参数配置 ==========
export const listConfig = (params) => request({ url: '/system/config/list', method: 'GET', params })
export const getConfig = (configId) => request({ url: `/system/config/${configId}`, method: 'GET' })
export const addConfig = (data) => request({ url: '/system/config', method: 'POST', data })
export const updateConfig = (data) => request({ url: '/system/config', method: 'PUT', data })
export const delConfig = (configId) => request({ url: `/system/config/${configId}`, method: 'DELETE' })
export const refreshConfigCache = () => request({ url: '/system/config/refreshCache', method: 'DELETE' })

// ========== 系统-部门 ==========
export const listDept = (params) => request({ url: '/system/dept/list', method: 'GET', params })
export const listDeptExcludeChild = (deptId) => request({ url: `/system/dept/list/exclude/${deptId}`, method: 'GET' })
export const getDept = (deptId) => request({ url: `/system/dept/${deptId}`, method: 'GET' })
export const addDept = (data) => request({ url: '/system/dept', method: 'POST', data })
export const updateDept = (data) => request({ url: '/system/dept', method: 'PUT', data })
export const delDept = (deptId) => request({ url: `/system/dept/${deptId}`, method: 'DELETE' })

// ========== 系统-字典数据 ==========
export const listData = (params) => request({ url: '/system/dict/data/list', method: 'GET', params })
export const getData = (dictCode) => request({ url: `/system/dict/data/${dictCode}`, method: 'GET' })
export const getDicts = (dictType) => request({ url: `/system/dict/data/type/${dictType}`, method: 'GET' })
export const addData = (data) => request({ url: '/system/dict/data', method: 'POST', data })
export const updateData = (data) => request({ url: '/system/dict/data', method: 'PUT', data })
export const delData = (dictCode) => request({ url: `/system/dict/data/${dictCode}`, method: 'DELETE' })

// ========== 系统-字典类型 ==========
export const listType = (params) => request({ url: '/system/dict/type/list', method: 'GET', params })
export const getType = (dictId) => request({ url: `/system/dict/type/${dictId}`, method: 'GET' })
export const addType = (data) => request({ url: '/system/dict/type', method: 'POST', data })
export const updateType = (data) => request({ url: '/system/dict/type', method: 'PUT', data })
export const delType = (dictId) => request({ url: `/system/dict/type/${dictId}`, method: 'DELETE' })
export const refreshDictCache = () => request({ url: '/system/dict/type/refreshCache', method: 'DELETE' })
export const optionselect = () => request({ url: '/system/dict/type/optionselect', method: 'GET' })

// ========== 系统-菜单 ==========
export const listMenu = (params) => request({ url: '/system/menu/list', method: 'GET', params })
export const getMenu = (menuId) => request({ url: `/system/menu/${menuId}`, method: 'GET' })
export const treeselect = () => request({ url: '/system/menu/treeselect', method: 'GET' })
export const roleMenuTreeselect = (roleId) => request({ url: `/system/menu/roleMenuTreeselect/${roleId}`, method: 'GET' })
export const addMenu = (data) => request({ url: '/system/menu', method: 'POST', data })
export const updateMenu = (data) => request({ url: '/system/menu', method: 'PUT', data })
export const delMenu = (menuId) => request({ url: `/system/menu/${menuId}`, method: 'DELETE' })

// ========== 系统-公告 ==========
export const listNotice = (params) => request({ url: '/system/notice/list', method: 'GET', params })
export const getNotice = (noticeId) => request({ url: `/system/notice/${noticeId}`, method: 'GET' })
export const addNotice = (data) => request({ url: '/system/notice', method: 'POST', data })
export const updateNotice = (data) => request({ url: '/system/notice', method: 'PUT', data })
export const delNotice = (noticeId) => request({ url: `/system/notice/${noticeId}`, method: 'DELETE' })

// ========== 系统-岗位 ==========
export const listPost = (params) => request({ url: '/system/post/list', method: 'GET', params })
export const getPost = (postId) => request({ url: `/system/post/${postId}`, method: 'GET' })
export const addPost = (data) => request({ url: '/system/post', method: 'POST', data })
export const updatePost = (data) => request({ url: '/system/post', method: 'PUT', data })
export const delPost = (postId) => request({ url: `/system/post/${postId}`, method: 'DELETE' })

// ========== 系统-角色 ==========
export const listRole = (params) => request({ url: '/system/role/list', method: 'GET', params })
export const getRole = (roleId) => request({ url: `/system/role/${roleId}`, method: 'GET' })
export const addRole = (data) => request({ url: '/system/role', method: 'POST', data })
export const updateRole = (data) => request({ url: '/system/role', method: 'PUT', data })
export const dataScope = (data) => request({ url: '/system/role/dataScope', method: 'PUT', data })
export const changeRoleStatus = (roleId, status) => request({ url: '/system/role/changeStatus', method: 'PUT', data: { roleId, status } })
export const delRole = (roleId) => request({ url: `/system/role/${roleId}`, method: 'DELETE' })
export const allocatedUserList = (params) => request({ url: '/system/role/authUser/allocatedList', method: 'GET', params })
export const unallocatedUserList = (params) => request({ url: '/system/role/authUser/unallocatedList', method: 'GET', params })
export const authUserCancelAll = (data) => request({ url: '/system/role/authUser/cancelAll', method: 'PUT', params: data })
export const authUserSelectAll = (data) => request({ url: '/system/role/authUser/selectAll', method: 'PUT', params: data })
// 角色：根据角色ID查询部门树（后端 dept.controller 的 roleDeptTreeselect，返回 { depts, checkedKeys }）
export const deptTreeSelect = (roleId) => request({ url: `/system/dept/roleDeptTreeselect/${roleId}`, method: 'GET' })

// ========== 系统-用户 ==========
export const listUser = (params, options = {}) => request({ url: '/system/user/list', method: 'GET', params, ...options })
export const getUserOptionsApi = () => request({ url: '/system/user', method: 'GET' })
export const getUser = (userId, options = {}) => request({ url: `/system/user/${parseStrEmpty(userId)}`, method: 'GET', ...options })
export const addUser = (data) => request({ url: '/system/user', method: 'POST', data })
export const updateUser = (data, options = {}) => request({ url: '/system/user', method: 'PUT', data, ...options })
export const delUser = (userId) => request({ url: `/system/user/${userId}`, method: 'DELETE' })
export const resetUserPwd = (userId, password) => request({ url: '/system/user/resetPwd', method: 'PUT', data: { userId, password } })
export const changeUserStatus = (userId, status) => request({ url: '/system/user/changeStatus', method: 'PUT', data: { userId, status } })
export const getUserProfile = () => request({ url: '/system/user/profile', method: 'GET' })
export const updateUserProfile = (data) => request({ url: '/system/user/profile', method: 'PUT', data })
export const updateUserPwd = (oldPassword, newPassword) => request({ url: '/system/user/profile/updatePwd', method: 'PUT', data: { oldPassword, newPassword } })
export const uploadAvatar = (data) => request({ url: '/system/user/profile/avatar', method: 'POST', data })
export const getPaginationPref = () => request({ url: '/system/user/pref/pagination', method: 'GET' })
export const updatePaginationPref = (data) => request({ url: '/system/user/pref/pagination', method: 'PUT', data })
export const getAuthRole = (userId) => request({ url: `/system/user/authRole/${userId}`, method: 'GET' })
export const updateAuthRole = (data) => request({ url: '/system/user/authRole', method: 'PUT', params: data })
// 用户：部门下拉树
export const userDeptTreeSelect = () => request({ url: '/system/dept/treeselect', method: 'GET' })

// ========== 系统-短信 ==========
export const listSmsChannel = (params) => request({ url: '/system/sms/channel/list', method: 'GET', params })
export const getSmsChannel = (id) => request({ url: `/system/sms/channel/${id}`, method: 'GET' })
export const enabledSmsChannel = () => request({ url: '/system/sms/channel/enabled-list', method: 'GET' })
export const addSmsChannel = (data) => request({ url: '/system/sms/channel', method: 'POST', data })
export const updateSmsChannel = (data) => request({ url: '/system/sms/channel', method: 'PUT', data })
export const delSmsChannel = (ids) => request({ url: `/system/sms/channel/${ids}`, method: 'DELETE' })
export const listSmsTemplate = (params) => request({ url: '/system/sms/template/list', method: 'GET', params })
export const getSmsTemplate = (id) => request({ url: `/system/sms/template/${id}`, method: 'GET' })
export const addSmsTemplate = (data) => request({ url: '/system/sms/template', method: 'POST', data })
export const updateSmsTemplate = (data) => request({ url: '/system/sms/template', method: 'PUT', data })
export const delSmsTemplate = (ids) => request({ url: `/system/sms/template/${ids}`, method: 'DELETE' })
export const listSmsLog = (params) => request({ url: '/system/sms/log/list', method: 'GET', params })
export const sendTestSms = (data) => request({ url: '/system/sms/send-test', method: 'POST', data })

// ========== 系统-社交登录 ==========
export const listSocialClient = (params) => request({ url: '/system/social/client/list', method: 'GET', params })
export const getSocialClient = (id) => request({ url: `/system/social/client/${id}`, method: 'GET' })
export const addSocialClient = (data) => request({ url: '/system/social/client', method: 'POST', data })
export const updateSocialClient = (data) => request({ url: '/system/social/client', method: 'PUT', data })
export const delSocialClient = (ids) => request({ url: `/system/social/client/${ids}`, method: 'DELETE' })

// ========== 系统-邮件 ==========
export const listMailAccount = (params) => request({ url: '/system/mail/account/list', method: 'GET', params })
export const getMailAccount = (id) => request({ url: `/system/mail/account/${id}`, method: 'GET' })
export const enabledMailAccount = () => request({ url: '/system/mail/account/enabled-list', method: 'GET' })
export const addMailAccount = (data) => request({ url: '/system/mail/account', method: 'POST', data })
export const updateMailAccount = (data) => request({ url: '/system/mail/account', method: 'PUT', data })
export const delMailAccount = (ids) => request({ url: `/system/mail/account/${ids}`, method: 'DELETE' })
export const listMailTemplate = (params) => request({ url: '/system/mail/template/list', method: 'GET', params })
export const getMailTemplate = (id) => request({ url: `/system/mail/template/${id}`, method: 'GET' })
export const addMailTemplate = (data) => request({ url: '/system/mail/template', method: 'POST', data })
export const updateMailTemplate = (data) => request({ url: '/system/mail/template', method: 'PUT', data })
export const delMailTemplate = (ids) => request({ url: `/system/mail/template/${ids}`, method: 'DELETE' })
export const listMailLog = (params) => request({ url: '/system/mail/log/list', method: 'GET', params })
export const sendTestMail = (data) => request({ url: '/system/mail/send-test', method: 'POST', data })

// ========== 系统-站内信 ==========
export const listNotifyTemplate = (params) => request({ url: '/system/notify/template/list', method: 'GET', params })
export const getNotifyTemplate = (id) => request({ url: `/system/notify/template/${id}`, method: 'GET' })
export const addNotifyTemplate = (data) => request({ url: '/system/notify/template', method: 'POST', data })
export const updateNotifyTemplate = (data) => request({ url: '/system/notify/template', method: 'PUT', data })
export const delNotifyTemplate = (ids) => request({ url: `/system/notify/template/${ids}`, method: 'DELETE' })
export const sendTestNotify = (data) => request({ url: '/system/notify/send-test', method: 'POST', data })
export const myNotifyList = (params) => request({ url: '/system/notify/message/my-list', method: 'GET', params })
// 后台轮询，失败静默（如未建表/未登录），不弹错误提示
export const notifyUnreadCount = () => request({ url: '/system/notify/message/unread-count', method: 'GET', silent: true })
export const readNotify = (ids) => request({ url: '/system/notify/message/read', method: 'PUT', data: { ids } })
export const readAllNotify = () => request({ url: '/system/notify/message/read-all', method: 'PUT' })
export const delNotifyMessage = (ids) => request({ url: `/system/notify/message/${ids}`, method: 'DELETE' })

// ========== 系统-敏感词 ==========
export const listSensitiveWord = (params) => request({ url: '/system/sensitive-word/list', method: 'GET', params })
export const getSensitiveWord = (id) => request({ url: `/system/sensitive-word/${id}`, method: 'GET' })
export const addSensitiveWord = (data) => request({ url: '/system/sensitive-word', method: 'POST', data })
export const updateSensitiveWord = (data) => request({ url: '/system/sensitive-word', method: 'PUT', data })
export const delSensitiveWord = (ids) => request({ url: `/system/sensitive-word/${ids}`, method: 'DELETE' })
export const testSensitiveWord = (text) => request({ url: '/system/sensitive-word/test', method: 'POST', data: { text } })

// ========== 系统-租户 ==========
export const listTenant = (params) => request({ url: '/system/tenant/list', method: 'GET', params })
export const getTenant = (tenantId) => request({ url: `/system/tenant/${tenantId}`, method: 'GET' })
export const addTenant = (data) => request({ url: '/system/tenant', method: 'POST', data })
export const updateTenant = (data) => request({ url: '/system/tenant', method: 'PUT', data })
export const delTenant = (tenantId) => request({ url: `/system/tenant/${tenantId}`, method: 'DELETE' })

// ========== 系统-租户套餐 ==========
export const listPackage = (params) => request({ url: '/system/tenant-package/list', method: 'GET', params })
export const getPackage = (packageId) => request({ url: `/system/tenant-package/${packageId}`, method: 'GET' })
export const listEnabledPackage = () => request({ url: '/system/tenant-package/enabled-list', method: 'GET' })
export const addPackage = (data) => request({ url: '/system/tenant-package', method: 'POST', data })
export const updatePackage = (data) => request({ url: '/system/tenant-package', method: 'PUT', data })
export const delPackage = (packageId) => request({ url: `/system/tenant-package/${packageId}`, method: 'DELETE' })

// ========== 基础设施-文件 ==========
export const listFile = (params) => request({ url: '/infra/file/list', method: 'GET', params })
export const delFile = (ids) => request({ url: `/infra/file/${ids}`, method: 'DELETE' })
export const listFileConfig = (params) => request({ url: '/infra/file/config/list', method: 'GET', params })
export const addFileConfig = (data) => request({ url: '/infra/file/config', method: 'POST', data })
export const updateFileConfig = (data) => request({ url: '/infra/file/config', method: 'PUT', data })
export const setFileConfigMaster = (id) => request({ url: `/infra/file/config/${id}/master`, method: 'PUT' })
export const delFileConfig = (ids) => request({ url: `/infra/file/config/${ids}`, method: 'DELETE' })

// ========== 基础设施-API 日志 ==========
export const listApiAccessLog = (params) => request({ url: '/infra/api-log/access/list', method: 'GET', params })
export const cleanApiAccessLog = () => request({ url: '/infra/api-log/access/clean', method: 'DELETE' })
export const listApiErrorLog = (params) => request({ url: '/infra/api-log/error/list', method: 'GET', params })
export const processApiErrorLog = (id, status) => request({ url: `/infra/api-log/error/${id}/process`, method: 'PUT', params: { status } })

// ========== 监控-ClickHouse ==========
export const getChTablesApi = () => request({ url: '/monitor/clickhouse/tables', method: 'GET' })
export const getChColumnsApi = (tableName) => request({ url: `/monitor/clickhouse/columns/${tableName}`, method: 'GET' })
export const getChDataApi = (tableName, params) => request({ url: `/monitor/clickhouse/data/${tableName}`, method: 'GET', params })
export const getChCreateSqlApi = (tableName) => request({ url: `/monitor/clickhouse/create-sql/${tableName}`, method: 'GET' })
export const getChDdlContentApi = () => request({ url: '/monitor/clickhouse/ddl-content', method: 'GET' })
export const getChSchemaSnapshotApi = () => request({ url: '/monitor/clickhouse/schema-snapshot', method: 'GET' })
export const getChSchemaDiffApi = () => request({ url: '/monitor/clickhouse/schema-diff', method: 'GET' })
export const executeChDdlApi = () => request({ url: '/monitor/clickhouse/execute-ddl', method: 'POST' })

// ========== 监控-API 访问与错误观测 ==========
export const getApiAccessLogsApi = (params) => request({ url: '/monitor/api-access/logs', params })
export const getApiAccessConfigApi = () => request({ url: '/monitor/api-access/config' })
export const updateApiAccessConfigApi = (data) => request({ url: '/monitor/api-access/config', method: 'PUT', data })
export const deleteApiAccessLogsApi = (records) => request({ url: '/monitor/api-access/logs/batch-delete', method: 'POST', data: { records } })
export const clearApiAccessLogsApi = () => request({ url: '/monitor/api-access/logs', method: 'DELETE' })
export const getObservabilityErrorsApi = (params) => request({ url: '/monitor/errors/logs', params })
export const deleteObservabilityErrorsApi = (records) => request({ url: '/monitor/errors/logs/batch-delete', method: 'POST', data: { records } })
export const clearObservabilityErrorsApi = () => request({ url: '/monitor/errors/logs', method: 'DELETE' })

// ========== 工具-代码生成 ==========
export const listTable = (params) => request({ url: '/tool/gen/list', method: 'GET', params })
export const listDbTable = (params) => request({ url: '/tool/gen/db/list', method: 'GET', params })
export const getGenTable = (tableId) => request({ url: `/tool/gen/${tableId}`, method: 'GET' })
export const updateGenTable = (data) => request({ url: '/tool/gen', method: 'PUT', data })
export const importTable = (data) => request({ url: '/tool/gen/importTable', method: 'POST', params: data })
export const previewTable = (tableId) => request({ url: `/tool/gen/preview/${tableId}`, method: 'GET' })
export const delTable = (tableId) => request({ url: `/tool/gen/${tableId}`, method: 'DELETE' })
export const genCode = (tableName) => request({ url: `/tool/gen/genCode/${tableName}`, method: 'GET' })
export const synchDb = (tableName) => request({ url: `/tool/gen/synchDb/${tableName}`, method: 'GET' })
