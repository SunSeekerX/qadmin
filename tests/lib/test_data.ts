import { env } from '@/lib/env'

// 测试数据前缀 qa_test_<后端>_：<后端> 段让三端并发写时唯一键互不相撞(qa_test_nestjs_/go_/rust_)；
// 仍以 qa_test_ 打头，全局清理可 LIKE 'qa_test_%' 一把扫，各端自清理用 TEST_PREFIX 只删自己的数据
export const TEST_PREFIX = `qa_test_${env.BACKEND}_`
