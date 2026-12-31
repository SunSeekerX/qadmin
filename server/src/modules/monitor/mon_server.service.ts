/*
https://docs.nestjs.com/providers#services
*/

import * as os from 'os'
import { readFile, stat, statfs } from 'fs/promises'

import { Injectable, Logger, OnModuleInit } from '@nestjs/common'
import * as systeminformation from 'systeminformation'

import { getLocalIpAddresses } from 'src/common/utils'

// os.platform() 的内部代号 → 可展示的系统名，口径对齐 systeminformation 的 osInfo().platform
// （它在 win32 下返回 'Windows'，其余平台原样返回）。仅用于系统名缓存就绪前的首次请求兜底
const formatPlatformName = (platform: string): string => (platform === 'win32' ? 'Windows' : platform)
@Injectable()
export class ServerService implements OnModuleInit {
  private readonly logger = new Logger(ServerService.name)
  // CPU 采样基线: 容器 CPU 使用率需两次采样的 CPU 时间差值计算
  private lastCpuSample: { ts: number; userUsec: number; systemUsec: number } | null = null
  // 系统名 + 默认路由网卡 IP 的缓存（见 getSys 注释）：两者皆属低频变更，5 分钟刷一次足够。
  // 两项各自成功后各自推进时间戳，失败不锁 TTL（详见 refreshSysInfo 注释）
  private readonly SYS_INFO_TTL_MS = 300_000
  private defaultIpCache: string | null = null
  private osNameCache: string | null = null
  private defaultIpCacheAt = 0
  private osNameCacheAt = 0
  private sysInfoFetching = false

  // 启动即预热系统信息缓存，让「第一次」getSys() 就能拿到按默认路由挑出的真实 IP 与系统显示名。
  // 若只依赖 getSys() 内的惰性刷新，首屏请求必然先返回枚举兜底值——在装了 Docker/WSL/VMware
  // 虚拟网卡的机器上那大概率是 172.x 这类虚拟地址，等于「先显示一个错的、稍后自愈」。
  // 预热放 onModuleInit：此时尚未开始服务 HTTP，阻塞在这里不影响任何请求延迟（不是热路径），故可以 await。
  // refreshSysInfo 内部已按项 allSettled + 记日志，自身不抛，所以这里无需再 catch（加了反而是永不执行的死代码）。
  async onModuleInit(): Promise<void> {
    await this.refreshSysInfo(true, true)
  }

  // 读容器 cgroup v2 内存(used 与 docker stats 口径对齐: 扣掉可回收缓存); 非容器或无限制返回 null, 调用方降级整机
  private async readCgroupMemory(): Promise<{ used: number; limit: number } | null> {
    try {
      const maxRaw = (await readFile('/sys/fs/cgroup/memory.max', 'utf8')).trim()
      if (maxRaw === 'max') return null
      const limit = Number(maxRaw)
      const current = Number((await readFile('/sys/fs/cgroup/memory.current', 'utf8')).trim())
      if (!Number.isFinite(limit) || limit <= 0 || !Number.isFinite(current)) return null
      let inactiveFile = 0
      const matched = (await readFile('/sys/fs/cgroup/memory.stat', 'utf8')).match(/^inactive_file (\d+)/m)
      if (matched) inactiveFile = Number(matched[1])
      return { used: Math.max(0, current - inactiveFile), limit }
    } catch {
      return null
    }
  }

  // 读容器 cgroup v2 CPU 配额核数与累计 user/system 时间; 非容器返回 null
  private async readCgroupCpu(): Promise<{ quotaCores: number; userUsec: number; systemUsec: number } | null> {
    try {
      const [quotaStr, periodStr] = (await readFile('/sys/fs/cgroup/cpu.max', 'utf8')).trim().split(/\s+/)
      let quotaCores = os.cpus().length
      if (quotaStr !== 'max') {
        const quota = Number(quotaStr)
        const period = Number(periodStr)
        if (period > 0 && Number.isFinite(quota)) quotaCores = quota / period
      }
      const cpuStatRaw = await readFile('/sys/fs/cgroup/cpu.stat', 'utf8')
      const userUsec = Number(cpuStatRaw.match(/^user_usec (\d+)/m)?.[1])
      const systemUsec = Number(cpuStatRaw.match(/^system_usec (\d+)/m)?.[1])
      if (!Number.isFinite(userUsec) || !Number.isFinite(systemUsec)) return null
      return { quotaCores, userUsec, systemUsec }
    } catch {
      return null
    }
  }

  /* 获取cpu信息(容器内优先 cgroup 配额视角, 降级整机) */
  async getCpu() {
    const cg = await this.readCgroupCpu()
    if (cg) {
      const cpu = await systeminformation.cpu()
      const now = Date.now()
      let used = 0
      let sys = 0
      if (this.lastCpuSample && now > this.lastCpuSample.ts) {
        const denom = (now - this.lastCpuSample.ts) * 1000 * cg.quotaCores
        if (denom > 0) {
          used = Math.max(0, Math.min(100, ((cg.userUsec - this.lastCpuSample.userUsec) / denom) * 100))
          sys = Math.max(0, Math.min(100, ((cg.systemUsec - this.lastCpuSample.systemUsec) / denom) * 100))
        }
      }
      this.lastCpuSample = { ts: now, userUsec: cg.userUsec, systemUsec: cg.systemUsec }
      const cores = Math.round(cg.quotaCores * 10) / 10
      return {
        brand: cpu.brand,
        cpuNum: cores,
        physicalCores: cores,
        used: used.toFixed(2),
        sys: sys.toFixed(2),
        free: Math.max(0, 100 - used - sys).toFixed(2),
        scope: 'container',
      }
    }
    const cpu = await systeminformation.cpu()
    const currentLoad = await systeminformation.currentLoad()
    return {
      brand: cpu.brand,
      cpuNum: cpu.cores,
      physicalCores: cpu.physicalCores,
      used: currentLoad.currentLoadUser.toFixed(2),
      sys: currentLoad.currentLoadSystem.toFixed(2),
      free: (100 - currentLoad.currentLoadUser - currentLoad.currentLoadSystem).toFixed(2),
      scope: 'host',
    }
  }

  /* 获取内存信息(容器内优先 cgroup, 降级整机) */
  async getMem() {
    const cg = await this.readCgroupMemory()
    if (cg) {
      const total = cg.limit / (1024 * 1024 * 1024)
      const used = cg.used / (1024 * 1024 * 1024)
      return {
        total: total.toFixed(2),
        used: used.toFixed(2),
        free: (total - used).toFixed(2),
        usage: total > 0 ? ((used / total) * 100).toFixed(2) : '0.00',
        scope: 'container',
      }
    }
    const mem = await systeminformation.mem()
    const total = mem.total / (1024 * 1024 * 1024)
    const used = mem.used / (1024 * 1024 * 1024)
    return {
      total: total.toFixed(2),
      used: used.toFixed(2),
      free: (mem.free / (1024 * 1024 * 1024)).toFixed(2),
      usage: ((used / total) * 100).toFixed(2),
      scope: 'host',
    }
  }

  /* 服务器信息 */
  // [人工决策-2026-08-06 22:48:00] 改用 node:os + 缓存的默认网卡 IP，不在请求路径上走 systeminformation：
  // 它的两个调用各自会同步 spawn 子进程、阻塞整个事件循环：
  //   osInfo()            → osinfo.js 的 fqdn: getFQDN() → execSync('echo %COMPUTERNAME%.%USERDNSDOMAIN%')
  //   networkInterfaces() → getDefaultNetworkInterface() → execSync('netstat -r')（默认 rescan=true，缓存被绕过，每次必跑）
  // dashboard 轮询每轮都调本方法，实测 [PerfTracer] EventLoop p99≈165ms 即由此而来；
  // 更坑的是它把同一批里排在后面的 Redis 命令一起拖慢，日志报成「hgetall qadmin:workers 83ms」，
  // 而 Redis 侧实测 usec_per_call=26（26 微秒）、slowlog 0 条——埋点量到的是自己造的延迟（见全局规则「埋点不许自己制造被测量的延迟」）。
  //
  // computerIp 不能简单取「第一个非内网 IPv4」：开发机/宿主机普遍装着 Docker Desktop、WSL、VMware 虚拟网卡，
  // 枚举顺序里它们常排在真实网卡之前，前端「服务器IP」就会稳定显示成 172.x 这类虚拟地址，属误导。
  // 故取默认路由所在网卡（systeminformation 的 iface.default，即出网网卡），但该查询会 spawn 子进程，
  // 只在后台异步刷新并缓存（网卡与默认路由是低频变更信息，SYS_INFO_TTL_MS 足够），请求路径只读缓存。
  // 首次尚无缓存时退到 os.networkInterfaces() 的枚举结果兜底，保证接口立即可用、绝不阻塞事件循环。
  //
  // osName 必须给「系统显示名」而非 os.platform() 的内部代号：前端该字段的标签就是「操作系统」，
  // 直接展示给人看，win32 这种代号属接口语义回归（systeminformation 的 osInfo().platform 在 Windows 下
  // 返回 'Windows'，正是原实现的值）。故与 IP 同走后台缓存：请求路径只读缓存，绝不同步 spawn 子进程。
  getSys() {
    this.refreshSysInfoIfStale()
    return {
      computerName: os.hostname(),
      osName: this.osNameCache ?? formatPlatformName(os.platform()),
      computerIp: this.defaultIpCache ?? getLocalIpAddresses()[0] ?? '127.0.0.1',
      osArch: os.arch(),
    }
  }

  // 缓存过期则在后台刷新：fire-and-forget，失败只记日志不影响接口（热路径非关键写入，见全局规则「异步分层」）
  private refreshSysInfoIfStale(): void {
    const now = Date.now()
    const shouldRefreshIp = now - this.defaultIpCacheAt >= this.SYS_INFO_TTL_MS
    const shouldRefreshOs = now - this.osNameCacheAt >= this.SYS_INFO_TTL_MS
    if (this.sysInfoFetching || (!shouldRefreshIp && !shouldRefreshOs)) return
    // 独立 tick 发出，避免与本次响应的同步工作串在同一 tick 上（同「埋点不许自己制造被测量的延迟」的动机）
    // refreshSysInfo 自身不抛（内部按项 allSettled + 记日志），但仍挂 catch 防御未来改动引入
    // 未捕获的 rejection —— 事件回调里的异步调用必须兜住（全局规则「异步分层」）
    setImmediate(() => {
      this.refreshSysInfo(shouldRefreshIp, shouldRefreshOs).catch((e) => this.logger.warn(`[server] 刷新系统信息异常: ${e instanceof Error ? (e.stack || e.message) : String(e)}`))
    })
  }

  // 实际刷新动作：启动预热与惰性刷新共用这一份，避免两条路径口径漂移。
  // 两个查询各自独立结算，不用 Promise.all 的「全成全败」语义：
  // 它一旦有一个 reject，另一个已经拿到的结果会被一起丢掉，导致能更新的一项也白跑。
  // 系统名与默认路由 IP 是两件独立的事、各有各的兜底，故不仅要分开落盘，还要分开决定「这次查不查」：
  // 若只因 osInfo 失败就把 networkInterfaces 也跟着每轮重查，等于把已成功缓存的那一项又拖回热路径。
  private async refreshSysInfo(shouldRefreshIp: boolean, shouldRefreshOs: boolean): Promise<void> {
    if (this.sysInfoFetching) return
    this.sysInfoFetching = true
    try {
      const [netsResult, infoResult] = await Promise.allSettled([
        shouldRefreshIp ? systeminformation.networkInterfaces() : Promise.resolve(null),
        shouldRefreshOs ? systeminformation.osInfo() : Promise.resolve(null),
      ])

      if (shouldRefreshIp && netsResult.status === 'fulfilled') {
        const list = Array.isArray(netsResult.value) ? netsResult.value : [netsResult.value]
        const preferred = list.find((iface) => iface.default && iface.ip4 && !iface.internal)
          ?? list.find((iface) => iface.ip4 && !iface.internal && !iface.virtual)
          ?? list.find((iface) => iface.ip4 && !iface.internal)
        // 没有可用 IPv4 也是一次「查询成功」：此时应清空缓存并进入 TTL，避免每轮 dashboard 都重跑子进程查询
        this.defaultIpCache = preferred?.ip4 ?? null
        this.defaultIpCacheAt = Date.now()
      } else if (netsResult.status === 'rejected') {
        this.logger.warn(`[server] 查询网卡失败，沿用兜底 IP: ${netsResult.reason instanceof Error ? (netsResult.reason.stack || netsResult.reason.message) : String(netsResult.reason)}`)
      }

      if (shouldRefreshOs && infoResult.status === 'fulfilled') {
        this.osNameCache = infoResult.value?.platform || formatPlatformName(os.platform())
        this.osNameCacheAt = Date.now()
      } else if (infoResult.status === 'rejected') {
        this.logger.warn(`[server] 查询系统信息失败，沿用兜底系统名: ${infoResult.reason instanceof Error ? (infoResult.reason.stack || infoResult.reason.message) : String(infoResult.reason)}`)
      }
    } finally {
      this.sysInfoFetching = false
    }
  }

  /* 获取磁盘状态 */
  async getSysFiles() {
    // 真实磁盘文件系统类型白名单
    const realFsTypes = ['ext4', 'ext3', 'ext2', 'xfs', 'btrfs', 'ntfs', 'vfat', 'fat32', 'apfs', 'hfs', 'hfsplus', 'zfs', 'ufs', 'jfs', 'reiserfs', 'f2fs', 'exfat']
    const fsSize = await systeminformation.fsSize
    const disk = await fsSize()
    // df 返回顺序不可控，同一块盘可能 bind 到多处；按设备聚合，每盘取最贴近根的挂载点（段数最少，再按字典序）
    const preferMount = (a: string, b: string) => {
      const depthA = a.split('/').filter(Boolean).length
      const depthB = b.split('/').filter(Boolean).length
      return depthA !== depthB ? depthA < depthB : a < b
    }
    const byDevice = new Map<string, (typeof disk)[number]>()
    for (const item of disk) {
      if (!realFsTypes.includes(item.type.toLowerCase())) continue
      // 单文件 bind mount（挂载点是文件而非目录）不是真实磁盘，排除
      let isDir = false
      try {
        isDir = (await stat(item.mount)).isDirectory()
      } catch (e) {
        this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      }
      if (!isDir) continue
      const prev = byDevice.get(item.fs)
      if (!prev || preferMount(item.mount, prev.mount)) byDevice.set(item.fs, item)
    }
    // 按设备名排序，保证多设备时与 Go 端（sort.Strings）返回顺序一致
    const sysFilesArr = [...byDevice.values()]
      .sort((a, b) => (a.fs < b.fs ? -1 : a.fs > b.fs ? 1 : 0))
      .map((item) => {
        const dirName = item.fs
        const sysTypeName = item.type
        const typeName = item.mount
        const total = (item.size / (1024 * 1024 * 1024)).toFixed(2)
        const free = (item.size / (1024 * 1024 * 1024) - item.used / (1024 * 1024 * 1024)).toFixed(2)
        const used = (item.used / (1024 * 1024 * 1024)).toFixed(2)
        const usage = item.use.toFixed(2)
        return {
          dirName,
          sysTypeName,
          typeName,
          total,
          free,
          used,
          usage,
        }
      })
    // 容器里唯一真实块设备只通过单文件 bind mount 暴露时，兜底显示根分区（与 Go 端 len==0 fallback 一致）
    if (sysFilesArr.length === 0) {
      try {
        const stat = await statfs('/')
        const totalBytes = stat.blocks * stat.bsize
        const freeBytes = stat.bfree * stat.bsize
        const usedBytes = totalBytes - freeBytes
        const usage = totalBytes > 0 ? (usedBytes / totalBytes) * 100 : 0
        sysFilesArr.push({
          dirName: '/',
          sysTypeName: 'rootfs',
          typeName: '/',
          total: (totalBytes / (1024 * 1024 * 1024)).toFixed(2),
          free: (freeBytes / (1024 * 1024 * 1024)).toFixed(2),
          used: (usedBytes / (1024 * 1024 * 1024)).toFixed(2),
          usage: usage.toFixed(2),
        })
      } catch (e) {
        this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      }
    }
    return sysFilesArr
  }

  /* 获取Node信息 */
  getNode() {
    const uptimeSeconds = process.uptime()
    const days = Math.floor(uptimeSeconds / 86400)
    const hours = Math.floor((uptimeSeconds % 86400) / 3600)
    const minutes = Math.floor((uptimeSeconds % 3600) / 60)
    return {
      title: process.title,
      version: process.version,
      uptime: `${days}天${hours}小时${minutes}分钟`,
      execPath: process.execPath,
      cwd: process.cwd(),
      argv: process.argv.join(' '),
      loadAvg: os.loadavg(),
    }
  }
}
