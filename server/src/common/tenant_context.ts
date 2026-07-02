import { AsyncLocalStorage } from 'async_hooks'

import { env } from './env'

// 租户上下文，等价芋道 TenantContextHolder
// 基于 AsyncLocalStorage 贯穿整条异步请求链路

interface TenantStore {
  tenantId: number | undefined
  ignore: boolean
}

const storage = new AsyncLocalStorage<TenantStore>()

// 多租户是否开启（关闭时全部退化为系统租户 0，不做隔离）
export const isEnabled = (): boolean => env.tenantEnable

// 获取当前租户编号，无上下文返回 undefined
export const getTenantId = (): number | undefined => {
  return storage.getStore()?.tenantId
}

// 获取当前租户编号，无则抛异常（用于必须有租户的场景）
export const getRequiredTenantId = (): number => {
  const store = storage.getStore()
  if (!store || store.tenantId === undefined || store.tenantId === null) {
    throw new Error('租户上下文不存在租户编号')
  }
  return store.tenantId
}

// 是否已建立上下文（middleware 是否已包裹）
export const hasStore = (): boolean => {
  return storage.getStore() !== undefined
}

// 设置当前上下文的租户编号（供 Guard 从 JWT 回填，等价芋道 setTenantId）
// 依赖 store 是可变对象，mutate 后整条异步链路可见
export const setTenantId = (tenantId: number): void => {
  const store = storage.getStore()
  if (store) store.tenantId = tenantId
}

// 当前是否忽略租户过滤
export const isIgnore = (): boolean => {
  return storage.getStore()?.ignore === true
}

// 设置/清除当前上下文忽略租户过滤（供 @TenantIgnore 接口与系统级任务回填，等价芋道 setIgnore）
export const setIgnore = (value: boolean): void => {
  const store = storage.getStore()
  if (store) store.ignore = value
}

// 建立一个空租户上下文并执行（middleware 用，header 缺失时也建立可变 store 供后续回填）
export const runWithStore = <T>(tenantId: number | undefined, fn: () => T): T => {
  return storage.run({ tenantId, ignore: false }, fn)
}

// 在指定租户上下文中执行（等价 TenantUtils.execute）
export const runWithTenant = <T>(tenantId: number, fn: () => T): T => {
  return storage.run({ tenantId, ignore: false }, fn)
}

// 忽略租户过滤执行（等价 TenantUtils.executeIgnore），保留原 tenantId
export const runIgnore = <T>(fn: () => T): T => {
  const tenantId = storage.getStore()?.tenantId
  return storage.run({ tenantId, ignore: true }, fn)
}
