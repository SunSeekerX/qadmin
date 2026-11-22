// 业务示例与跨基础/业务边界契约：nav/isay/proxy_pool。
import { runContractCases } from '@/lib/contract_runner'

import { BIZ_CONTRACTS } from '@/contracts/registry'

for (const contract of BIZ_CONTRACTS) {
  runContractCases(contract)
}
