// 高频轮询端点的 200 access 行豁免清单（全项目单一实现）
//
// [人工决策-2026-08-05 10:52:31] 自 llysc 同步。收口理由：这类端点每客户端每几秒一次，200 access 行纯属重复——
// llysc 生产实测 check-captcha-required 一个端点在 NestJS 侧 149536 条、占 app-1.log 的 91%（26.4MB / 29MB）。
// 本项目同源同构、同有该端点，且 dashboard 是 5 秒轮询、多后端共库时各端各刷一份，量级只会更大。
//
// 三条纪律：
//  ① 只豁免 200（异常一律照记）——判据在调用方，本函数只回答「这条路径是不是高频轮询」。
//  ② 路径一律写**不含 API 前缀**的形态：本项目各后端前缀不同且可配（/api、/api-go、/api-rust …），
//     带前缀写就会因前缀不匹配而静默失效（llysc 侧判例：原豁免写成 '/api/relay/groups-health'，实测 0 命中）。
//  ③ 新增豁免前先自问「这个端点异常时还看得见吗」：本清单只挡 200，异常仍有 warn/error 行，
//     所以答案恒为「看得见」；但若某端点连异常都不落任何日志，就不该进这张表。
//
// 跨后端契约：其余后端（Go/Rust/…）如各自实现 access 日志豁免，清单必须与本文件逐字一致。
const HIGH_FREQUENCY_POLL_PATHS = [
  // 登录页每次加载/轮询都打（llysc 侧实测占 app 日志体积 91%，本清单的首要目标）
  '/check-captcha-required',
  // 后台首页监控看板：dashboard.vue 每 5 秒轮询（页面驻留期持续刷）
  '/monitor/dashboard',
  // 顶栏站内通知未读数：Navbar.vue 每 60 秒轮询，全后台页面常驻
  '/system/notify/message/unread-count',
]

// isHighFrequencyPollPath 判定请求路径是否属于高频轮询端点（传入路径可带任意 API 前缀）
//
// 用后缀匹配而非精确相等：各后端 API 前缀不同且可配，精确匹配就必须在这里感知前缀——那正是原豁免失效的成因。
// 后缀匹配的误伤面：只有以清单项结尾的其它路径才会被误挡，而清单项都是完整端点名（含前导 /），
// 不存在 /xxx/check-captcha-required 这类真实端点，故安全。
// 注意 '/monitor/dashboard' 是前缀式端点，其子路径（/monitor/dashboard/xxx）不会被本条命中，需要时各自登记。
export const isHighFrequencyPollPath = (reqPath: string): boolean =>
  HIGH_FREQUENCY_POLL_PATHS.some((path) => reqPath.endsWith(path))
