// 整站后端故障态 —— 当前选中的后端不可达时置位，由蒙层组件统一表达原因
// 移植自同源 llysc，剔除其 relay 转发路径专属逻辑(529 可重试码、tolerate503、跨源 base 判定)：
// qadmin 没有 relay 转发面，所有请求都打自己的后端，判定不需要那几个开关
import { ref, watch } from 'vue'

// client 站点故障态。admin 后台暂未接入(它有 Element Plus 的全局错误提示，且运维本就在挨个验证 12 端，
// 一台不通不该糊住整个后台)；若日后要接，按 llysc 的做法**另加一个 ref**、不要复用本 ref——
// 两侧后端选择彼此独立(backendId / clientBackendId)，共用一个 ref 会让 client 后端挂了把后台页也糊上
export const clientBackendUnavailable = ref(false)

// ========== 故障判定(纯函数) ==========

// 表示「这台后端不可用」的状态码：nginx 在后端进程挂掉/连不上时生成 502/504，维护类网关可能给 503。
// 业务错误(4xx/500/601)一律不算——那是单接口问题，不是整站问题
const GATEWAY_STATUS = new Set([502, 503, 504])

// http.js 失败态约定：res 为 null 时 json = { code, msg, abortType }，code 408=超时/取消、0=网络层失败(DNS/拒连/CORS)。
// abortType==='abort' 是调用方主动取消(切页/点中断)，绝不能判成故障——否则用户点一次「停止」就糊蒙层
export const isTransportFailure = (json) => json?.abortType === 'timeout' || json?.code === 0

export const isGatewayStatus = (status) => GATEWAY_STATUS.has(status)

// ========== 请求闸门 ==========

// 故障态期间返回的占位结果：形状与各 onResponse 的失败态一致({code,msg,data:null})，调用方原有守卫即可处理。
// 不弹 toast——整站原因由蒙层统一表达，逐个接口报错只会刷屏
const gatedResult = () => ({ code: 503, msg: undefined, data: null })

// 判定一次请求的返回值是否代表整站故障。只看各 onResponse 归一化后的 { code, abortType }。
// 非普通对象(Blob / 原始 Response)一律不算
const isSiteFailure = (result) => {
  if (!result || typeof result !== 'object' || typeof result.code !== 'number') return false
  return isTransportFailure(result) || isGatewayStatus(result.code)
}

// 给一个 http 实例套上故障闸门：故障态期间短路请求(各页轮询定时器仍在跑，放行只是持续打必然失败的请求)，
// 正常态下按返回值反过来置位故障态。恢复探测走 backend_config.refreshLatencyFresh 的裸 fetch，不经本闸门。
// 例外 responseType==='response'(SSE/流式)：调用方按 Response 语义消费，返回占位对象会炸。
// detect=false 只享受短路、不参与置位：适合非关键旁路请求——它们失败本就静默降级，
// 让它们拉起整站蒙层属于以小博大；故障由页面主数据请求负责判定
export const gateHttp = (http, flag, { detect = true } = {}) => async (config) => {
  if (config.responseType === 'response') return http(config)
  if (flag.value) return gatedResult()
  const result = await http(config)
  if (detect && isSiteFailure(result)) flag.value = true
  return result
}

// ========== 恢复后补发主请求 ==========

// 故障态清除后必须让页面重拉主数据，否则会稳定停在假空态：故障期间闸门把请求短路成 { code:503, data:null }，
// 页面的 res.code === 200 守卫不写入任何数据、loading 也已关掉；蒙层自动恢复只收起遮罩不 reload
// (有意为之——用户没操作过，reload 会毁掉页面上未提交的输入)，没有这个钩子页面就永远显示「暂无内容」。
// 用 watch 而非在蒙层里反向调页面方法：蒙层是 App.vue 常驻的全局件，不该知道任何具体页面的存在
export const onBackendRecovered = (flag, refetch) => watch(flag, (unavailable, was) => {
  if (was && !unavailable) refetch()
})
