import { z } from 'zod'

import { defineLifecycle } from '@/lib/types'
import { ok, paged, dataObj, unauthorized } from '@/lib/schemas'
import { TEST_PREFIX } from '@/lib/test_data'

const pagedAny = z.object({ code: z.literal(200), data: z.object({ rows: z.array(z.any()), total: z.number() }).passthrough() }).passthrough()
// userName 是 varchar(30)，前缀 qa_test_<后端>_ 已占 13-15 字符，故后缀取短的 action_user(qa_test_rust_action_user=24)
const TEMP_USER = `${TEST_PREFIX}action_user`
const TEMP_ROLE_KEY = `${TEST_PREFIX}system_action_role`
const TEMP_ROLE_NAME = `${TEST_PREFIX}系统动作角色`
const JOB_NAME = `${TEST_PREFIX}job`

export default defineLifecycle({
  module: 'system.actions',
  steps: [
    {
      id: 'update_pagination_pref',
      description: '保存个人分页偏好',
      method: 'PUT',
      path: '/system/user/pref/pagination',
      body: { key: 'qa:test', size: 33 },
      response: { schema: ok() },
    },
    {
      id: 'verify_pagination_pref',
      description: '读取个人分页偏好并确认已保存',
      method: 'GET',
      path: '/system/user/pref/pagination',
      response: { schema: z.object({ code: z.literal(200), msg: z.string(), data: z.object({ pageSizes: z.array(z.number()), pagination: z.record(z.string(), z.number()) }).passthrough() }).passthrough() },
      after: (data) => {
        if (data.pagination['qa:test'] !== 33) throw new Error(`分页偏好未保存，实际 ${JSON.stringify(data.pagination)}`)
      },
    },
    {
      id: 'update_profile',
      description: '修改个人资料',
      method: 'PUT',
      path: '/system/user/profile',
      body: { nickName: 'admin-qa-profile', phonenumber: '13800000000', email: 'qa@example.com', sex: '1' },
      response: { schema: ok() },
    },
    {
      id: 'verify_profile',
      description: '读取个人资料确认更新生效',
      method: 'GET',
      path: '/system/user/profile',
      response: { schema: dataObj() },
      after: (data) => {
        if (data.user?.nickName !== 'admin-qa-profile') throw new Error(`个人资料未更新，nickName=${data.user?.nickName}`)
      },
    },
    {
      id: 'create_temp_user',
      description: '创建系统动作测试用户',
      method: 'POST',
      path: '/system/user',
      body: { userName: TEMP_USER, nickName: '系统动作用户', password: 'Test123456', status: '0', postIds: [], roleIds: [] },
      response: { schema: ok() },
    },
    {
      id: 'find_temp_user_id',
      description: '反查系统动作测试用户 id',
      method: 'GET',
      path: '/system/user/list',
      query: { pageNum: 1, pageSize: 10, userName: TEMP_USER },
      response: { schema: pagedAny },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((item) => item.userName === TEMP_USER)
        if (!row) throw new Error(`反查不到测试用户 ${TEMP_USER}`)
        ctx.vars.tempUserId = row.userId
      },
    },
    {
      id: 'create_temp_role',
      description: '创建系统动作测试角色',
      method: 'POST',
      path: '/system/role',
      body: { roleName: TEMP_ROLE_NAME, roleKey: TEMP_ROLE_KEY, roleSort: 98, status: '0', menuCheckStrictly: true, deptCheckStrictly: true, menuIds: [] },
      response: { schema: ok() },
    },
    {
      id: 'find_temp_role_id',
      description: '反查系统动作测试角色 id',
      method: 'GET',
      path: '/system/role/list',
      query: { pageNum: 1, pageSize: 10, roleName: TEMP_ROLE_NAME },
      response: { schema: pagedAny },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((item) => item.roleKey === TEMP_ROLE_KEY)
        if (!row) throw new Error(`反查不到测试角色 ${TEMP_ROLE_KEY}`)
        ctx.vars.tempRoleId = row.roleId
      },
    },
    {
      id: 'reset_user_pwd',
      description: '重置测试用户密码',
      method: 'PUT',
      path: '/system/user/resetPwd',
      body: (ctx) => ({ userId: ctx.vars.tempUserId, password: 'Test123456' }),
      response: { schema: ok() },
    },
    {
      id: 'change_user_status',
      description: '切换测试用户状态',
      method: 'PUT',
      path: '/system/user/changeStatus',
      body: (ctx) => ({ userId: ctx.vars.tempUserId, status: '1' }),
      response: { schema: ok() },
    },
    {
      id: 'verify_user_status',
      description: '确认测试用户状态更新生效',
      method: 'GET',
      path: (ctx) => `/system/user/${ctx.vars.tempUserId}`,
      response: { schema: dataObj() },
      after: (data) => {
        if (data.user?.status !== '1') throw new Error(`用户状态未更新，status=${data.user?.status}`)
      },
    },
    {
      id: 'restore_user_status',
      description: '恢复测试用户状态',
      method: 'PUT',
      path: '/system/user/changeStatus',
      body: (ctx) => ({ userId: ctx.vars.tempUserId, status: '0' }),
      response: { schema: ok() },
    },
    {
      id: 'update_user_auth_role',
      description: '给测试用户重新分配角色',
      method: 'PUT',
      path: '/system/user/authRole',
      query: (ctx) => ({ userId: ctx.vars.tempUserId, roleIds: String(ctx.vars.tempRoleId) }),
      response: { schema: ok() },
    },
    {
      id: 'verify_user_auth_role',
      description: '确认测试用户角色分配生效',
      method: 'GET',
      path: (ctx) => `/system/user/authRole/${ctx.vars.tempUserId}`,
      response: { schema: dataObj().or(z.object({ roles: z.array(z.any()), user: z.any() }).passthrough()) },
      after: (data, ctx) => {
        const roles = data.roles || []
        const checked = roles.filter((item: any) => item.flag === true)
        if (!checked.some((item: any) => Number(item.roleId) === Number(ctx.vars.tempRoleId))) {
          throw new Error(`用户角色未分配成功: ${JSON.stringify(checked)}`)
        }
      },
    },
    {
      id: 'role_auth_user_select_all',
      description: '给测试角色分配测试用户',
      method: 'PUT',
      path: '/system/role/authUser/selectAll',
      query: (ctx) => ({ roleId: ctx.vars.tempRoleId, userIds: String(ctx.vars.tempUserId) }),
      response: { schema: ok() },
    },
    {
      id: 'verify_role_allocated_user',
      description: '确认测试角色已分配测试用户',
      method: 'GET',
      path: '/system/role/authUser/allocatedList',
      query: (ctx) => ({ roleId: ctx.vars.tempRoleId, pageNum: 1, pageSize: 20, userName: TEMP_USER }),
      response: { schema: pagedAny },
      after: (data, ctx) => {
        if (!(data.rows as any[]).some((item) => Number(item.userId) === Number(ctx.vars.tempUserId))) {
          throw new Error(`角色分配用户未生效: ${JSON.stringify(data.rows)}`)
        }
      },
    },
    {
      id: 'role_auth_user_cancel',
      description: '取消测试角色对测试用户的授权',
      method: 'PUT',
      path: '/system/role/authUser/cancel',
      body: (ctx) => ({ roleId: ctx.vars.tempRoleId, userId: ctx.vars.tempUserId }),
      response: { schema: ok() },
    },
    {
      id: 'verify_role_unallocated_user',
      description: '确认测试用户回到未分配列表',
      method: 'GET',
      path: '/system/role/authUser/unallocatedList',
      query: (ctx) => ({ roleId: ctx.vars.tempRoleId, pageNum: 1, pageSize: 20, userName: TEMP_USER }),
      response: { schema: pagedAny },
      after: (data, ctx) => {
        if (!(data.rows as any[]).some((item) => Number(item.userId) === Number(ctx.vars.tempUserId))) {
          throw new Error(`用户未回到未分配列表: ${JSON.stringify(data.rows)}`)
        }
      },
    },
    {
      id: 'role_auth_user_select_all_again',
      description: '再次分配测试用户',
      method: 'PUT',
      path: '/system/role/authUser/selectAll',
      query: (ctx) => ({ roleId: ctx.vars.tempRoleId, userIds: String(ctx.vars.tempUserId) }),
      response: { schema: ok() },
    },
    {
      id: 'role_auth_user_cancel_all',
      description: '批量取消测试角色对测试用户的授权',
      method: 'PUT',
      path: '/system/role/authUser/cancelAll',
      query: (ctx) => ({ roleId: ctx.vars.tempRoleId, userIds: String(ctx.vars.tempUserId) }),
      response: { schema: ok() },
    },
    {
      id: 'role_data_scope',
      description: '更新测试角色数据权限',
      method: 'PUT',
      path: '/system/role/dataScope',
      body: (ctx) => ({
        roleId: ctx.vars.tempRoleId,
        roleName: TEMP_ROLE_NAME,
        roleKey: TEMP_ROLE_KEY,
        roleSort: 98,
        dataScope: '1',
        menuCheckStrictly: true,
        deptCheckStrictly: true,
        status: '0',
        deptIds: [],
      }),
      response: { schema: ok() },
    },
    {
      id: 'login_as_temp_user',
      description: '临时用户登录，准备验证个人密码修改',
      method: 'GET',
      path: '/getInfo',
      response: { schema: z.object({ code: z.literal(200), msg: z.string(), data: z.object({ permissions: z.array(z.string()), roles: z.array(z.string()), user: z.any() }).passthrough() }).passthrough() },
      after: async (_data, ctx) => {
        ctx.vars.adminToken = ctx.token
        ctx.token = await ctx.login(TEMP_USER, 'Test123456')
      },
    },
    {
      id: 'temp_user_profile',
      description: '读取临时用户个人资料',
      method: 'GET',
      path: '/system/user/profile',
      response: { schema: dataObj() },
    },
    {
      id: 'temp_user_update_pwd',
      description: '临时用户修改自己的密码',
      method: 'PUT',
      path: '/system/user/profile/updatePwd',
      body: { oldPassword: 'Test123456', newPassword: 'NewTest123456' },
      response: { schema: ok() },
      after: async (_data, ctx) => {
        ctx.token = await ctx.login(TEMP_USER, 'NewTest123456')
      },
    },
    {
      id: 'verify_temp_user_new_pwd',
      description: '确认临时用户可用新密码重登',
      method: 'GET',
      path: '/system/user/profile',
      response: { schema: dataObj() },
      after: (_data, ctx) => {
        ctx.token = ctx.vars.adminToken
      },
    },
    {
      id: 'refresh_config_cache',
      description: '刷新参数缓存',
      method: 'DELETE',
      path: '/system/config/refreshCache',
      response: { schema: ok() },
    },
    {
      id: 'refresh_dict_cache',
      description: '刷新字典缓存',
      method: 'DELETE',
      path: '/system/dict/type/refreshCache',
      response: { schema: ok() },
    },
    {
      id: 'config_list_after_refresh',
      description: '刷新缓存后配置列表仍可正常读取',
      method: 'GET',
      path: '/system/config/list',
      query: { pageNum: 1, pageSize: 10 },
      response: { schema: pagedAny },
    },
    {
      id: 'job_detail',
      description: '读取定时任务详情',
      method: 'GET',
      path: '/monitor/job/1',
      response: { schema: dataObj() },
    },
    {
      id: 'job_update',
      description: '更新定时任务名称',
      method: 'PUT',
      path: '/monitor/job',
      body: {
        jobId: 1,
        jobName: 'demo任务-qa',
        jobGroup: 'DEFAULT',
        invokeTarget: 'demo',
        cronExpression: '0 */5 * * * ?',
        misfirePolicy: '3',
        concurrent: '1',
        status: '0',
        tenantScope: '0',
      },
      response: { schema: ok() },
    },
    {
      id: 'job_verify_update',
      description: '确认定时任务更新生效',
      method: 'GET',
      path: '/monitor/job/1',
      response: { schema: dataObj() },
      after: (data) => {
        if (data.jobName !== 'demo任务-qa') throw new Error(`任务更新未生效，jobName=${data.jobName}`)
      },
    },
    {
      id: 'job_change_status',
      description: '切换定时任务状态',
      method: 'PUT',
      path: '/monitor/job/changeStatus',
      body: { jobId: 1, status: '1' },
      response: { schema: ok() },
    },
    {
      id: 'job_verify_status',
      description: '确认定时任务状态更新生效',
      method: 'GET',
      path: '/monitor/job/1',
      response: { schema: dataObj() },
      after: (data) => {
        if (data.status !== '1') throw new Error(`任务状态未更新，status=${data.status}`)
      },
    },
    {
      id: 'job_delete_missing',
      description: '删除不存在的定时任务应返回成功',
      method: 'DELETE',
      path: '/monitor/job/999999999',
      response: { schema: ok() },
    },
    {
      id: 'create_temp_job',
      description: '新增测试定时任务',
      method: 'POST',
      path: '/monitor/job',
      body: {
        jobName: JOB_NAME,
        jobGroup: 'DEFAULT',
        invokeTarget: 'demo',
        cronExpression: '0 */5 * * * ?',
        misfirePolicy: '3',
        concurrent: '1',
        status: '0',
        tenantScope: '0',
      },
      response: { schema: ok() },
    },
    {
      id: 'find_temp_job_id',
      description: '按名称反查测试定时任务 id',
      method: 'GET',
      path: '/monitor/job/list',
      query: { pageNum: 1, pageSize: 20, jobName: JOB_NAME },
      response: { schema: pagedAny },
      after: (data, ctx) => {
        const row = (data.rows as any[]).find((item) => item.jobName === JOB_NAME)
        if (!row) throw new Error(`反查不到测试定时任务 ${JOB_NAME}`)
        ctx.vars.tempJobId = row.jobId
      },
    },
    {
      id: 'delete_temp_job',
      description: '删除测试定时任务',
      method: 'DELETE',
      path: (ctx) => `/monitor/job/${ctx.vars.tempJobId}`,
      response: { schema: ok() },
    },
    {
      id: 'process_api_error_missing',
      description: '处理不存在的错误日志应业务失败',
      method: 'PUT',
      path: '/infra/api-log/error/999999999/process',
      query: { status: 1 },
      expect: 'bizError',
      response: { schema: z.object({ code: z.number().refine((value) => value !== 200), msg: z.string() }).passthrough() },
    },
    {
      id: 'auth_role_detail',
      description: '读取用户角色授权详情',
      method: 'GET',
      path: '/system/user/authRole/1',
      response: { schema: dataObj().or(z.object({ roles: z.array(z.any()), user: z.any() }).passthrough()) },
    },
    {
      id: 'read_all_notify',
      description: '全部已读站内信',
      method: 'PUT',
      path: '/system/notify/message/read-all',
      response: { schema: ok() },
    },
    {
      id: 'read_notify_empty',
      description: '标记空消息数组已读',
      method: 'PUT',
      path: '/system/notify/message/read',
      body: { ids: [] },
      response: { schema: ok() },
    },
    {
      id: 'verify_notify_unread_after_read_all',
      description: '确认全部已读后未读数为 0',
      method: 'GET',
      path: '/system/notify/message/unread-count',
      response: { schema: dataObj(z.number()) },
      after: (data) => {
        if (data !== 0) throw new Error(`未读数未清零，实际 ${data}`)
      },
    },
    {
      id: 'delete_notify_empty',
      description: '删除空消息数组应返回成功',
      method: 'DELETE',
      path: '/system/notify/message/',
      response: { schema: ok() },
    },
    {
      id: 'delete_notify_missing',
      description: '删除不存在消息应返回成功',
      method: 'DELETE',
      path: '/system/notify/message/999999999',
      response: { schema: ok() },
    },
    {
      id: 'notify_send_test_missing_template',
      description: '发送不存在模板的站内信应业务失败',
      method: 'POST',
      path: '/system/notify/send-test',
      body: { templateCode: 'qa_missing_tpl', userId: 1, params: { name: 'qa' } },
      expect: 'bizError',
      response: { schema: z.object({ code: z.number().refine((value) => value !== 200), msg: z.string() }).passthrough() },
    },
    {
      id: 'clear_cache_key_missing',
      description: '清理不存在缓存键',
      method: 'DELETE',
      path: '/monitor/cache/clearCacheKey/qadmin:sys:dict:qa_missing',
      response: { schema: ok() },
    },
    {
      id: 'clear_cache_name',
      description: '按缓存分类清理字典缓存',
      method: 'DELETE',
      path: '/monitor/cache/clearCacheName/qadmin:sys:dict',
      response: { schema: ok() },
    },
    {
      id: 'verify_cache_name_cleared',
      description: '确认字典缓存分类已清空',
      method: 'GET',
      path: '/monitor/cache/getKeys/qadmin:sys:dict',
      response: { schema: dataObj(z.array(z.any())) },
      after: (data) => {
        if (!Array.isArray(data)) throw new Error(`getKeys 应返回数组，实际: ${JSON.stringify(data)?.slice(0, 200)}`)
        if (data.length !== 0) throw new Error(`缓存分类未清空: ${JSON.stringify(data)}`)
      },
    },
    {
      id: 'unlock_logininfor',
      description: '解锁不存在登录失败记录应返回成功',
      method: 'GET',
      path: '/monitor/logininfor/unlock/qa_test_user',
      response: { schema: ok() },
    },
    {
      id: 'gen_delete_missing',
      description: '删除不存在生成配置应返回成功',
      method: 'DELETE',
      path: '/tool/gen/999999999',
      response: { schema: ok() },
    },
    {
      id: 'gen_synch_db',
      description: '同步已导入生成表结构',
      method: 'GET',
      path: '/tool/gen/synchDb/sys_user',
      response: { schema: ok() },
    },
    {
      id: 'gen_update_missing',
      description: '修改不存在生成配置应返回成功',
      method: 'PUT',
      path: '/tool/gen',
      body: { tableId: 999999999, tableName: 'sys_user', tableComment: 'sys_user', className: 'SysUser', tplCategory: 'crud', packageName: '', moduleName: 'system', businessName: 'user', functionName: '用户', functionAuthor: '', genType: '0', genPath: '/', treeCode: '', treeParentCode: '', treeName: '', subTableName: '', subTableFkName: '', columns: [] },
      response: { schema: ok() },
    },
    {
      id: 'gen_import_table_empty',
      description: '空表名导入应 no-op 成功',
      method: 'POST',
      path: '/tool/gen/importTable',
      query: { tables: '' },
      response: { schema: ok() },
    },
    {
      id: 'delete_file_missing',
      description: '删除不存在文件应返回成功',
      method: 'DELETE',
      path: '/infra/file/999999999',
      response: { schema: ok() },
    },
    {
      id: 'unbind_social_missing',
      description: '解绑不存在社交账号应返回成功',
      method: 'DELETE',
      path: '/system/social/unbind/qa_test_type',
      response: { schema: ok() },
    },
    {
      id: 'logout',
      description: '退出登录',
      method: 'POST',
      path: '/logout',
      response: { schema: ok() },
    },
    {
      id: 'verify_logout',
      description: '确认登出后原 token 已失效',
      method: 'GET',
      path: '/getInfo',
      expect: 'unauthorized',
      response: { schema: unauthorized() },
      after: async (_data, ctx) => {
        ctx.token = await ctx.login()
      },
    },
    {
      id: 'verify_relogin_after_logout',
      description: '确认重登后请求恢复正常',
      method: 'GET',
      path: '/getInfo',
      response: { schema: z.object({ code: z.literal(200), msg: z.string(), data: z.object({ permissions: z.array(z.string()), roles: z.array(z.string()), user: z.any() }).passthrough() }).passthrough() },
    },
    {
      id: 'clean_api_access_log',
      description: '触发清空访问日志接口',
      method: 'DELETE',
      path: '/infra/api-log/access/clean',
      response: { schema: ok() },
    },
  ],
  cleanup: async (ctx) => {
    if (ctx.vars.tempUserId) await ctx.del(`/system/user/${ctx.vars.tempUserId}`).catch(() => {})
    if (ctx.vars.tempRoleId) await ctx.del(`/system/role/${ctx.vars.tempRoleId}`).catch(() => {})
  },
})
