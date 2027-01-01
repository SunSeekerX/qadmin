import { lookup as dnsLookup, resolve4, resolve6 } from 'dns'
import { BlockList, isIP } from 'net'

// SSRF 防护（自 llysc server/src/common/ssrf_guard.ts 同步）
// 系统边界防护：凡「用户/管理员填 URL → 服务端去请求」的路径都必须过这里，禁止各处内联手写黑名单。
//
// 三层，按调用场景选：
// Layer 1: isPrivateHostname — hostname 字面量检查（不做 DNS，最快，同步）
// Layer 2: validateTargetHostname — 字面量 + DNS 全量解析(A/AAAA) 校验（发请求前调，异步）
// Layer 3: createSafeLookup — 每次连接时校验解析结果并 pin 到已验证 IP（挂 undici Agent connect.lookup，
//          杜绝「校验后到连接前 DNS 变了」的 rebinding 窗口）

// 私有 IP 段（RFC 1918 + loopback + link-local + CGNAT + 文档保留 + unspecified）
const PRIVATE_IPV4_SUBNETS: Array<[string, number]> = [
  ['0.0.0.0', 8], ['10.0.0.0', 8], ['100.64.0.0', 10], ['127.0.0.0', 8], ['169.254.0.0', 16],
  ['172.16.0.0', 12], ['192.0.0.0', 24], ['192.0.2.0', 24], ['192.168.0.0', 16], ['198.18.0.0', 15],
  ['198.51.100.0', 24], ['203.0.113.0', 24], ['224.0.0.0', 4], ['240.0.0.0', 4],
]

const ipv4ToMappedIpv6 = (ipv4: string): string => {
  const parts = ipv4.split('.').map(Number)
  const hi = ((parts[0] << 8) | parts[1]).toString(16)
  const lo = ((parts[2] << 8) | parts[3]).toString(16)
  return `::ffff:${hi}:${lo}`
}

// 解析任意合法 IPv6 字符串，若命中 ::ffff:0:0/96（含点分、压缩十六进制、全展开形式）则提取末 4 字节为 IPv4
const extractIpv4MappedIpv6 = (ip: string): string | null => {
  const lower = ip.toLowerCase()
  const halves = lower.split('::')
  if (halves.length > 2) return null

  const parseSegment = (segment: string): number[] | null => {
    if (!segment) return []
    const tokens = segment.split(':')
    const groups: number[] = []
    for (let i = 0; i < tokens.length; i++) {
      const tok = tokens[i]
      if (tok.includes('.')) {
        if (i !== tokens.length - 1 || isIP(tok) !== 4) return null
        const octets = tok.split('.').map(Number)
        groups.push((octets[0] << 8) | octets[1], (octets[2] << 8) | octets[3])
      } else {
        const val = parseInt(tok, 16)
        if (Number.isNaN(val) || val < 0 || val > 0xffff) return null
        groups.push(val)
      }
    }
    return groups
  }

  let groups: number[]
  if (halves.length === 1) {
    const parsed = parseSegment(halves[0])
    if (!parsed || parsed.length !== 8) return null
    groups = parsed
  } else {
    const left = parseSegment(halves[0])
    const right = parseSegment(halves[1])
    if (!left || !right || left.length + right.length >= 8) return null
    const fill = new Array<number>(8 - left.length - right.length).fill(0)
    groups = [...left, ...fill, ...right]
  }

  if (
    groups[0] === 0 && groups[1] === 0 && groups[2] === 0 &&
    groups[3] === 0 && groups[4] === 0 && groups[5] === 0xffff
  ) {
    const hi = groups[6]
    const lo = groups[7]
    return `${(hi >> 8) & 0xff}.${hi & 0xff}.${(lo >> 8) & 0xff}.${lo & 0xff}`
  }
  return null
}

const privateIpBlockList = new BlockList()
for (const [network, prefix] of PRIVATE_IPV4_SUBNETS) {
  privateIpBlockList.addSubnet(network, prefix, 'ipv4')
  privateIpBlockList.addSubnet(ipv4ToMappedIpv6(network), prefix + 96, 'ipv6')
}
for (const [network, prefix] of [
  ['::', 128], ['::1', 128], ['100::', 64], ['64:ff9b::', 96], ['64:ff9b:1::', 48],
  ['fc00::', 7], ['fe80::', 10], ['fec0::', 10], ['ff00::', 8], ['2001:db8::', 32],
] as Array<[string, number]>) privateIpBlockList.addSubnet(network, prefix, 'ipv6')

export const isPrivateIp = (ip: string): boolean => {
  const normalized = ip.replace(/^\[|\]$/g, '').trim()
  // 带 zone 的链路本地 IPv6（如 fe80::1%eth0）直接拦
  if (normalized.includes('%')) return true
  const family = isIP(normalized)
  if (family === 4) return privateIpBlockList.check(normalized, 'ipv4')
  if (family === 6) {
    const mappedV4 = extractIpv4MappedIpv6(normalized)
    if (mappedV4) return privateIpBlockList.check(mappedV4, 'ipv4')
    return privateIpBlockList.check(normalized, 'ipv6')
  }
  return false
}

// 检查 hostname 是否是私有地址字面量或 localhost（不做 DNS 解析）
export const isPrivateHostname = (hostname: string): boolean => {
  if (!hostname) return false
  const h = hostname.toLowerCase()
  // localhost 系列
  if (h === 'localhost' || h.endsWith('.localhost')) return true
  // 内网专用顶级域：.local 是 mDNS/Bonjour，.internal 是云厂商内网域（GCP/AWS 内部服务发现）。
  // 二者按定义不可能是公网地址，且 DNS 层可能解析成功，故在字面量层直接拦
  if (h.endsWith('.local') || h.endsWith('.internal')) return true
  // IPv4 / IPv6 字面量（含裸 IPv6 与 bracket 记法）
  const bare = h.startsWith('[') && h.endsWith(']') ? h.slice(1, -1) : h
  if (bare.includes('%') || isIP(bare)) return isPrivateIp(bare)
  return false
}

// 构建连接期 DNS 校验 lookup（挂 undici connect.lookup / net·tls.connect 的 lookup / https-proxy-agent 的 lookup）
// 每次连接都解析并校验返回的所有 IP 非私网, 连接固定到 lookup 返回的已验证 IP（pin）; 不缓存, 杜绝 DNS rebinding
export type SafeLookupCallback = (err: Error | null, address?: any, family?: number) => void

export const createSafeLookup = () =>
  (hostname: string, options: any, callback: SafeLookupCallback) => {
    dnsLookup(hostname, options, (err: any, address: any, family: number) => {
      if (err) return callback(err)
      // options.all=true 时 address 是 [{ address, family }] 数组, 否则是单个字符串
      const list: Array<{ address: string }> = Array.isArray(address) ? address : [{ address: address as string }]
      for (const a of list) {
        if (isPrivateIp(a.address)) return callback(new Error(`SSRF blocked: ${hostname} resolved to private IP ${a.address}`))
      }
      callback(null, address, family)
    })
  }

// DNS 全量解析目标 hostname 并验证所有解析 IP 均非私网（发请求前调）
// 同时检查 IPv4(A 记录) 和 IPv6(AAAA 记录)，任一解析到私网即拒绝；两族都失败(域名无法解析)也拒绝
export const validateTargetHostname = (hostname: string): Promise<void> => {
  if (isPrivateHostname(hostname)) return Promise.reject(new SsrfBlockedError(hostname))
  // IP 字面量(v4/v6, 含裸 IPv6 与 bracket 记法)在此自判私网/公网: 私网拒、公网放行；
  // 绝不能对 IP 字面量做 resolve4/resolve6(真实 DNS 查询，对 IP 无 A/AAAA 记录必失败)，否则公网 IP 被误判 DNS resolve failed 而拒。
  // 不复用上面 isPrivateHostname 的放行结论——它漏判裸 IPv6(如 ::1/fc00::1)，此处直接对 stripped 判私网防绕过
  const literal = hostname.replace(/^\[|\]$/g, '')
  if (isIP(literal)) return isPrivateIp(literal) ? Promise.reject(new SsrfBlockedError(hostname)) : Promise.resolve()
  return new Promise<void>((resolve, reject) => {
    let pending = 2
    let blocked = false
    let hasAnyResult = false
    const check = (addresses: string[]) => {
      for (const addr of addresses) {
        if (isPrivateIp(addr)) {
          blocked = true
          reject(new SsrfBlockedError(`${hostname} resolved to private IP ${addr}`))
          return
        }
      }
    }
    const done = () => {
      if (--pending === 0 && !blocked) {
        if (!hasAnyResult) {
          reject(new SsrfBlockedError(`${hostname} (DNS resolve failed)`))
        } else {
          resolve()
        }
      }
    }
    resolve4(hostname, (err, addrs) => {
      if (!blocked && !err && addrs?.length) { hasAnyResult = true; check(addrs) }
      if (!blocked) done()
    })
    resolve6(hostname, (err, addrs) => {
      if (!blocked && !err && addrs?.length) { hasAnyResult = true; check(addrs) }
      if (!blocked) done()
    })
  })
}

// 用户提供的 URL 写入/探测校验：结构化解析 + 协议白名单 + 私网字面量 + DNS 全解析(A/AAAA)。
// 合法公网 http(s) 放行；非法/私网/无法解析 throw SsrfBlockedError。
// 注意：过了本校验仍必须给请求设 redirect:'manual'——跟随重定向会绕过这里的判定（302 到 127.0.0.1）
const allowedFetchSchemes = new Set(['http:', 'https:'])
export const validateFetchUrl = (rawUrl: string): Promise<void> => {
  let parsed: URL
  try { parsed = new URL(rawUrl.trim()) } catch { return Promise.reject(new SsrfBlockedError(rawUrl)) }
  if (!allowedFetchSchemes.has(parsed.protocol.toLowerCase())) return Promise.reject(new SsrfBlockedError(rawUrl))
  if (!parsed.hostname) return Promise.reject(new SsrfBlockedError(rawUrl))
  return validateTargetHostname(parsed.hostname)
}

// SSRF 安全的 URL 可达性探测（HEAD 请求），用于「管理员填 URL → 服务端探测其有效性」的场景。
//
// [人工决策-2026-08-05 12:18:44] 为什么必须有这个函数、而不是「validateFetchUrl 预校验 + fetch」：
// 那个组合留着 DNS rebinding 窗口——预校验解析一次（拿到公网 IP、放行），fetch 建连时底层**重新解析**，
// 攻击者控制的 DNS 只要在这两次解析之间把记录 rebind 到 127.0.0.1/内网，请求就照样打进内网。
// 校验与连接必须共用同一次解析结果，即「连接期校验 + pin 到已验证 IP」，这正是 createSafeLookup 的用途。
//
// 实现选原生 node:http/https 而非 fetch + undici dispatcher：① 全局 fetch 不接受 lookup 选项，
// 要 pin 就得引 undici 的 Agent（本项目未装该依赖）；② 原生 request 的 lookup 选项在建连时被调用、
// 连接走的正是它返回的地址（已实测），够用且零新依赖；③ 两端（pi/qadmin）实现得以逐字一致。
//
// 三层防护同时生效：协议白名单 + 私网字面量/DNS 全解析（validateFetchUrl）+ 连接期 pin（本函数）。
// 另：恒不跟随重定向——跟随会绕过上面所有判定（302 指向 127.0.0.1）；3xx 按「可达」计入 ok。
export const ssrfSafeProbe = async (rawUrl: string, timeoutMs = 5000): Promise<{ ok: boolean; status?: number }> => {
  await validateFetchUrl(rawUrl)
  const parsed = new URL(rawUrl.trim())
  const isHttps = parsed.protocol.toLowerCase() === 'https:'
  const transport = isHttps ? await import('https') : await import('http')

  return new Promise((resolve, reject) => {
    const req = transport.request(
      {
        hostname: parsed.hostname,
        port: parsed.port || (isHttps ? 443 : 80),
        path: parsed.pathname + parsed.search,
        method: 'HEAD',
        timeout: timeoutMs,
        // 连接期校验 + pin：解析出的所有 IP 都过私网判定，连接固定到已验证地址，不留 rebinding 窗口
        lookup: createSafeLookup(),
      },
      (res) => {
        const status = res.statusCode ?? 0
        res.resume() // HEAD 无 body，但仍需 drain 以释放 socket
        req.destroy()
        // 探测只回答「站点是否可达」，不回答「这个路径是否返回 200」。
        // 2xx/3xx 可达；405/501 是服务器明确表态「我活着，但不支持 HEAD 这个方法」，同样算可达
        // （很多站点与 CDN 对 HEAD 直接回 405）。真正的不可达是连接层失败（走 error 分支）、
        // 4xx/5xx 里的其余码（404 路径不存在、502 上游挂了）才判无效。
        const methodNotSupported = status === 405 || status === 501
        resolve({ ok: (status >= 200 && status < 400) || methodNotSupported, status })
      },
    )
    // SSRF 拦截由 createSafeLookup 以 Error 形式抛在 lookup 回调里，会走到这里
    req.on('error', (e) => reject(e))
    req.on('timeout', () => { req.destroy(new Error(`probe timeout after ${timeoutMs}ms`)) })
    req.end()
  })
}

// SSRF 错误类型（调用方 catch 识别，与普通网络错误区分）
export class SsrfBlockedError extends Error {
  readonly ssrfBlocked = true
  constructor(url: string) { super(`SSRF blocked: ${url}`) }
}
