/*
https://docs.nestjs.com/providers#services
*/

import * as os from 'os'
import { readFile, stat, statfs } from 'fs/promises'

import { Injectable, Logger } from '@nestjs/common'
import * as systeminformation from 'systeminformation'
@Injectable()
export class ServerService {
  private readonly logger = new Logger(ServerService.name)
  // CPU 采样基线: 容器 CPU 使用率需两次采样的 CPU 时间差值计算
  private lastCpuSample: { ts: number; userUsec: number; systemUsec: number } | null = null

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
  async getSys() {
    const osInfo = await systeminformation.osInfo()
    const networkInterfaces = await systeminformation.networkInterfaces
    const net = await networkInterfaces()
    return {
      computerName: osInfo.hostname,
      osName: osInfo.platform,
      computerIp: net[0].ip4,
      osArch: osInfo.arch,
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
