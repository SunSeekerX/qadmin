// access 行日志级别判据（全项目单一实现）
//
// [人工决策-2026-08-05 10:52:31] 自 llysc 同步。收口理由与判据全表都在这里，禁止在拦截器里内联比较状态码。
//
// 起因（llysc 侧实测，本项目同源同构）：LogInterceptor 的 logNext（handler 正常返回）一律走 logger.log，
// 于是 handler 里直接 res.status(4xx) 后返回的请求落 LOG 级混进 app 日志；而 logError 分支（抛异常）
// 才按状态码分 warn/error——同一个 403 走哪条链决定它是 LOG 还是 WARN，这不是级别语义而是实现细节泄漏。
// 本函数把两条链统一到同一张表上。
//
// 判据分三档，语义是「读到这一行的人该不该采取行动」：
//   - error：我方代码或依赖出了不该出的问题，值班要看（真 500、非预期 5xx）
//   - warn：不是我方 bug 的失败，聚合起来看趋势、单条不必追（客户端 4xx、网关层 502/504、确定性边界 501）
//   - log：正常完成
//
// 三条边界（审查勿扩围）：
//  ① 502/504 归 warn 不是「降噪把问题藏起来」：它们是网关/上游层语义，我方代码没出错；
//     留在 error 只会挤掉真问题。
//  ② 500 恒留 error：那是「真·内部 bug」的信号，掩成 warn 等于自我遮蔽。
//  ③ 501 归 warn：它是「端点边界存在但不实现」与「功能未启用/未配置」的确定性对外码，重发必然同样失败，
//     属我方明确的能力边界而非代码出错。判据的分界不是「4xx 还是 5xx」而是「是不是我方 bug」——
//     501 与 500 同为 5xx 却分属两侧，正是这条分界的说明性用例。

export type AccessLogLevel = 'log' | 'warn' | 'error'

// 「不是我方 bug」的 5xx，归 warn。两类语义合成一张表：
//   外部原因（重试即可）：502/504 网关层语义；
//   确定性本地边界（重发必然同样失败，客户端该停手）：501 not_implemented。
const NON_BUG_STATUSES = new Set([502, 504, 501])

// resolveAccessLogLevel 按状态码 + 是否本地门禁拒绝，判定 access 行该用哪个级别
// localReject：本地门禁拒绝（限流/鉴权/配额等确定性关卡）即便被包装成 5xx 也恒 warn，非上游故障
export const resolveAccessLogLevel = (status: number, localReject = false): AccessLogLevel => {
  if (status < 400) return 'log'
  if (status < 500) return 'warn'
  if (localReject) return 'warn'
  if (NON_BUG_STATUSES.has(status)) return 'warn'
  return 'error'
}
