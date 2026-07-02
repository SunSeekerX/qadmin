import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { okBase } from '@/lib/schemas'

// 公共可用性：无需登录的接口能正常响应，证明后端进程 + 公共路由 + 多租户头处理正常
export default defineContract({
  module: 'base.app',
  endpoints: [
    {
      id: 'captcha_image',
      method: 'GET',
      path: '/captchaImage',
      description: '获取图形验证码（公开，后端存活探针）',
      auth: 'none',
      response: {
        status: 200,
        schema: z.object({ ...okBase, data: z.object({ uuid: z.string(), img: z.string() }).passthrough() }).passthrough(),
      },
    },
  ],
})
