// 业务模块契约测试（本地无外部依赖）：nav/i18n/api_log/sensitive_word/notify/tenant/proxy_pool 等
import { runContractCases } from '@/lib/contract_runner'

import { BIZ_CONTRACTS } from '@/contracts/registry'

for (const contract of BIZ_CONTRACTS) {
  runContractCases(contract)
}
