// 统一 storage 引擎层 —— 零依赖, 可整体复制移植到任何前端项目
// 同步内核 + area 硬隔离 + 内存兜底 + Base64/XOR 混淆 + 描述符驱动的 ttl/version 校验
// 移植: 复制本文件 + index.js 一行不改, 重写 storage_keys.js, 入口 configure({ prefix })

// ========== 可插拔配置(唯一注入点) ==========

const config = {
  // 落盘 key 全局前缀, 移植时改这里或 configure 注入
  prefix: 'qadmin:',
  // 真加密钩子, 默认 noop(混淆已防肉眼), 真加密时注入 Web Crypto 同步包装
  encrypt: (raw) => raw,
  decrypt: (raw) => raw,
  // 写失败/配额满/解析损坏回调, 默认 console, 使用方注入上报(解耦端点)
  onError: (key, error) => console.warn('[storage]', key, error),
  // IndexedDB 大容量适配器接口, 默认 null 不实现(留扩展点)
  adapter: null,
}

// 部分覆盖, 可多次调用累加
export const configure = (options) => Object.assign(config, options)

// ========== 混淆 codec(字节层 XOR + Base64, 防肉眼) ==========

const XOR_KEY = [0x71, 0x61, 0x64, 0x6d, 0x69, 0x6e]

// 字符串 → UTF-8 字节 → 逐字节 XOR → Base64
const encode = (plain) => {
  const bytes = new TextEncoder().encode(plain)
  for (let i = 0; i < bytes.length; i++) bytes[i] ^= XOR_KEY[i % XOR_KEY.length]
  let bin = ''
  for (const b of bytes) bin += String.fromCharCode(b)
  return btoa(bin)
}

// Base64 → 逐字节 XOR(自逆) → UTF-8 字节 → 字符串
const decode = (cipher) => {
  const bin = atob(cipher)
  const bytes = new Uint8Array(bin.length)
  for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i) ^ XOR_KEY[i % XOR_KEY.length]
  return new TextDecoder().decode(bytes)
}

// ========== area 硬隔离: 主后端选择 + 内存兜底(按 area 分桶, 永不跨桶) ==========

const memLocal = new Map()
const memSession = new Map()
const memOf = (area) => (area === 'session' ? memSession : memLocal)

// 惰性探测结果缓存(隐私模式/禁用时为 false)
/** @type {{ local: boolean | undefined, session: boolean | undefined }} */
const probe = { local: undefined, session: undefined }

const testStore = (name) => {
  try {
    const store = name === 'session' ? sessionStorage : localStorage
    store.setItem('__qadmin_probe__', '1')
    store.removeItem('__qadmin_probe__')
    return true
  } catch {
    return false
  }
}

// 返回可用的 web storage, 不可用返 null(走内存桶)
const pickStore = (area) => {
  const name = area === 'session' ? 'session' : 'local'
  if (probe[name] === undefined) probe[name] = testStore(name)
  if (!probe[name]) return null
  return name === 'session' ? sessionStorage : localStorage
}

const writeBackend = (area, key, raw) => {
  const store = pickStore(area)
  if (store) {
    try {
      store.setItem(key, raw)
      // 写持久层成功 → 清掉该 key 的内存兜底, 避免旧降级值遮蔽新值
      memOf(area).delete(key)
      return true
    } catch (error) {
      // 配额满等 → 降级到对应 area 的内存桶, 不跨桶
      config.onError(key, error)
    }
  }
  memOf(area).set(key, raw)
  return true
}

const readBackend = (area, key) => {
  // 内存兜底优先: 它只在持久层写失败(配额满/隐私模式)时有值, 代表该 key 降级后的最新值
  // 写持久层成功会清掉内存桶该 key, 故正常态内存桶为空, 直接读持久层
  const mem = memOf(area)
  if (mem.has(key)) return mem.get(key)
  const store = pickStore(area)
  return store ? store.getItem(key) : null
}

const removeAt = (area, key) => {
  const store = pickStore(area)
  if (store) {
    try {
      store.removeItem(key)
    } catch (error) {
      config.onError(key, error)
    }
  }
  memOf(area).delete(key)
}

// ========== 描述符解析与包装校验 ==========

// 描述符 area 缺省 = local; def 可能是静态对象或动态函数已调用的结果
const resolveDef = (def) => ({ area: 'local', ...def })

const fullKey = (def) => config.prefix + def.name

// 写入包装: 有 ttl 或 version 才套 {w,v,e,d} 标记体, 否则裸存
const wrap = (def, value) => {
  if (def.ttl === undefined && def.version === undefined) return value
  const expire = def.ttl ? Date.now() + def.ttl * 1000 : 0
  return { w: 1, v: def.version ?? 0, e: expire, d: value }
}

// 读取校验: 由描述符驱动(非猜数据结构), 旧裸值视为版本不符
const unwrap = (def, key, parsed, fallback) => {
  // 描述符无 ttl/version → 裸值直接返回
  if (def.ttl === undefined && def.version === undefined) return parsed
  const wrapped = parsed != null && parsed.w === 1
  // 声明 version: 旧裸值(无标记)记为版本 0, 不符则迁移或丢弃
  if (def.version !== undefined) {
    const oldVersion = wrapped ? parsed.v : 0
    if (oldVersion !== def.version) {
      const oldValue = wrapped ? parsed.d : parsed
      if (def.migrate) {
        const migrated = def.migrate(oldValue, oldVersion)
        setStorage(def, migrated)
        return migrated
      }
      removeAt(def.area, key)
      return fallback
    }
  }
  // 声明 ttl: 仅包装体带过期戳, 过期硬清除
  if (def.ttl !== undefined && wrapped && parsed.e && Date.now() > parsed.e) {
    removeAt(def.area, key)
    return fallback
  }
  return wrapped ? parsed.d : parsed
}

// ========== 同步内核 API ==========

const setStorage = (def, value) => {
  const resolved = resolveDef(def)
  const key = fullKey(resolved)
  let raw = encode(JSON.stringify(wrap(resolved, value)))
  if (resolved.encrypt) raw = config.encrypt(raw)
  return writeBackend(resolved.area, key, raw)
}

const getStorage = (def, fallback) => {
  const resolved = resolveDef(def)
  const key = fullKey(resolved)
  let raw = readBackend(resolved.area, key)
  if (raw == null) return fallback
  try {
    if (resolved.encrypt) raw = config.decrypt(raw)
    return unwrap(resolved, key, JSON.parse(decode(raw)), fallback)
  } catch (error) {
    // 损坏/格式不符 → 清除并返回兜底
    config.onError(key, error)
    removeAt(resolved.area, key)
    return fallback
  }
}

const removeStorage = (def) => {
  const resolved = resolveDef(def)
  removeAt(resolved.area, fullKey(resolved))
}

const MISS = Symbol('miss')
const hasStorage = (def) => getStorage(def, MISS) !== MISS

// 只清本前缀 key, 遍历 local/session + 两个内存桶, 不误删第三方
const clearAllStorage = () => {
  for (const name of ['local', 'session']) {
    const store = pickStore(name)
    if (!store) continue
    const keys = []
    for (let i = 0; i < store.length; i++) {
      const key = store.key(i)
      if (key && key.startsWith(config.prefix)) keys.push(key)
    }
    for (const key of keys) removeAt(name, key)
  }
  for (const key of [...memLocal.keys()]) if (key.startsWith(config.prefix)) memLocal.delete(key)
  for (const key of [...memSession.keys()]) if (key.startsWith(config.prefix)) memSession.delete(key)
}

export const storage = {
  get: getStorage,
  set: setStorage,
  remove: removeStorage,
  has: hasStorage,
  clearAll: clearAllStorage,
  configure,
}
