import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { paged, dataObj, unauthorized, bizError } from '@/lib/schemas'

// 外部依赖模块（mail/sms/social/gen/file）：测本地无依赖部分（配置/模板/渠道/日志的查询），
// 以及触发外部服务但无真实凭据时应正确返回业务错误的端点。
// 文件上传已在 upload_actions.lifecycle.ts 覆盖，不在此重复。
export default defineContract({
  module: 'external.readonly',
  endpoints: [
    // ---- mail（SMTP，发送需真实账号）----
    { id: 'mail_account_list', method: 'GET', path: '/system/mail/account/list', description: '邮箱账号分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },
    { id: 'mail_account_enabled', method: 'GET', path: '/system/mail/account/enabled-list', description: '启用的邮箱账号', auth: 'admin', response: { status: 200, schema: dataObj(z.array(z.any())) } },
    { id: 'mail_template_list', method: 'GET', path: '/system/mail/template/list', description: '邮件模板分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },
    { id: 'mail_log_list', method: 'GET', path: '/system/mail/log/list', description: '邮件发送日志分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },

    // ---- sms（短信网关，发送需真实密钥）----
    { id: 'sms_channel_list', method: 'GET', path: '/system/sms/channel/list', description: '短信渠道分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },
    { id: 'sms_channel_enabled', method: 'GET', path: '/system/sms/channel/enabled-list', description: '启用的短信渠道', auth: 'admin', response: { status: 200, schema: dataObj(z.array(z.any())) } },
    { id: 'sms_template_list', method: 'GET', path: '/system/sms/template/list', description: '短信模板分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },
    { id: 'sms_log_list', method: 'GET', path: '/system/sms/log/list', description: '短信发送日志分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },

    // ---- social（OAuth，登录/绑定需第三方）----
    { id: 'social_client_list', method: 'GET', path: '/system/social/client/list', description: '社交客户端配置分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },

    // ---- gen（代码生成）----
    { id: 'gen_list', method: 'GET', path: '/tool/gen/list', description: '代码生成表分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },
    { id: 'gen_db_list', method: 'GET', path: '/tool/gen/db/list', description: '数据库表列表(可导入)', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },

    // ---- file（对象存储/本地盘，上传下载不测）----
    { id: 'file_config_list', method: 'GET', path: '/infra/file/config/list', description: '文件配置分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },
    { id: 'file_list', method: 'GET', path: '/infra/file/list', description: '文件记录分页', auth: 'admin', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: paged() } },

    // ---- 负向 ----
    { id: 'mail_account_no_token', method: 'GET', path: '/system/mail/account/list', description: '无 token 查询邮箱账号应鉴权失败', auth: 'admin', expect: 'unauthorized', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: unauthorized() } },
    { id: 'sms_channel_no_token', method: 'GET', path: '/system/sms/channel/list', description: '无 token 查询短信渠道应鉴权失败', auth: 'admin', expect: 'unauthorized', request: { query: { pageNum: 1, pageSize: 10 } }, response: { status: 200, schema: unauthorized() } },

    // ===== 外部依赖接口：无真实凭据/配置时应返回业务错误 =====
    {
      id: 'mail_send_no_account',
      method: 'POST',
      path: '/system/mail/send-test',
      description: '发送测试邮件-无有效模板应业务失败',
      auth: 'admin',
      expect: 'bizError',
      request: { body: { to: 'test@example.com', templateCode: 'qa_nonexistent_tpl', params: {} } },
      response: { status: 200, schema: bizError() },
    },
    {
      id: 'sms_send_no_channel',
      method: 'POST',
      path: '/system/sms/send-test',
      description: '发送测试短信-无有效模板应业务失败',
      auth: 'admin',
      expect: 'bizError',
      request: { body: { mobile: '13800000000', templateCode: 'qa_nonexistent_tpl', params: {} } },
      response: { status: 200, schema: bizError() },
    },
    {
      id: 'social_login_invalid_code',
      method: 'POST',
      path: '/system/social/login',
      description: 'OAuth 无效授权码应业务失败',
      auth: 'none',
      expect: 'bizError',
      request: { body: { type: 'github', code: 'invalid_code', redirectUri: 'http://localhost' } },
      response: { status: 200, schema: bizError() },
    },
    {
      id: 'gen_code_no_table',
      method: 'GET',
      path: '/tool/gen/genCode/qa_nonexistent_table',
      description: '生成代码-表不存在应业务失败',
      auth: 'admin',
      expect: 'bizError',
      response: { status: 200, schema: bizError() },
    },
  ],
})
