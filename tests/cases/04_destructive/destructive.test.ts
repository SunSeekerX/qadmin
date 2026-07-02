// 破坏性操作测试（真实执行）：清日志/清缓存/强退/重置诊断密钥
// 单独放 04_ 目录确保最后执行——清缓存会清登录态、清日志影响日志类断言，
// 不能在其它 case 之前跑。runLifecycle 自身在末尾重登验证自愈。
import { runLifecycle } from '@/lib/lifecycle_runner'

import monitorDestructive from '@/contracts/lifecycle/monitor_destructive.lifecycle'

export const LIFECYCLES = [monitorDestructive]

for (const lifecycle of LIFECYCLES) {
  runLifecycle(lifecycle)
}
