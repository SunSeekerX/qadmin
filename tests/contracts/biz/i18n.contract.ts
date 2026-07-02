import { z } from 'zod'

import { defineContract } from '@/lib/types'
import { dataObj } from '@/lib/schemas'

// i18n 全部 @Public，无需鉴权；纯读
export default defineContract({
  module: 'system.i18n',
  endpoints: [
    {
      id: 'langs',
      method: 'GET',
      path: '/system/i18n/langs',
      description: '支持的语言列表（公开）',
      auth: 'none',
      response: { status: 200, schema: dataObj(z.array(z.string())) },
    },
    {
      id: 'catalog',
      method: 'GET',
      path: '/system/i18n/catalog/zh-CN',
      description: 'zh-CN 语言文案包（公开）',
      auth: 'none',
      response: { status: 200, schema: dataObj() },
    },
    {
      id: 'translate',
      method: 'GET',
      path: '/system/i18n/t',
      description: '翻译指定 key（公开）',
      auth: 'none',
      request: { query: { key: 'validation.IsString' } },
      response: { status: 200, schema: dataObj() },
    },
  ],
})
