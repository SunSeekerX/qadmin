// 基座 API 单后端测试：对当前 TEST_ENV_FILE 指向的后端，逐契约验证「接口可用 + 数据结构正确」
// 运行：pnpm test（NestJS）/ pnpm test:go / pnpm test:rust
import { runContractCases } from '@/lib/contract_runner'

import { BASE_CONTRACTS } from '@/contracts/registry'

for (const contract of BASE_CONTRACTS) {
  runContractCases(contract)
}
