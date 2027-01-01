import { Injectable, Logger, OnModuleInit } from '@nestjs/common'
import { Interval } from '@nestjs/schedule'
import { InjectRepository } from '@nestjs/typeorm'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Repository } from 'typeorm'
import Redis from 'ioredis'
import * as tls from 'tls'
import { isIP } from 'net'

import { AbstractTlsFingerprintService } from './shared'
import { attachRedisConnLog } from 'src/common/redis_conn_log'
import { createSafeLookup, SsrfBlockedError, validateTargetHostname } from 'src/common/ssrf_guard'
import * as tenantContext from 'src/common/tenant_context'
import { ApiException } from 'src/common/types'
import { bizError } from 'src/common/i18n/error_code'
import { TlsFingerprintProfile } from './proxy.entities'
import { TlsFingerprintKeys } from './proxy_redis_keys'
import { CreateTlsFingerprintProfileDto, UpdateTlsFingerprintProfileDto } from './proxy.dto'

// 内置种子数据（2026 年最新浏览器 TLS 指纹，数据源: curl-impersonate 真实浏览器抓包签名）
const BUILTIN_PROFILES: Partial<TlsFingerprintProfile>[] = [
  {
    name: 'Chrome 136+',
    description: 'Chrome 136+ on Windows/macOS TLS fingerprint (2026)',
    ciphers: 'TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:AES256-SHA',
    ecdhCurve: 'X25519:P-256:P-384',
    sigalgs: 'ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:rsa_pkcs1_sha256:ecdsa_secp384r1_sha384:rsa_pss_rsae_sha384:rsa_pkcs1_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha512',
    alpnProtocols: ['h2', 'http/1.1'],
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
    isBuiltin: 1,
    status: 1,
    sort: 0,
  },
  {
    name: 'Firefox 144+',
    description: 'Firefox 144+ TLS fingerprint (2026)',
    ciphers: 'TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_256_GCM_SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:AES256-SHA',
    ecdhCurve: 'X25519:P-256:P-384:P-521',
    sigalgs: 'ecdsa_secp256r1_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha256:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512',
    alpnProtocols: ['h2', 'http/1.1'],
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
    isBuiltin: 1,
    status: 1,
    sort: 1,
  },
  {
    name: 'Safari 18.4 (macOS)',
    description: 'Safari 18.4 on macOS Sequoia TLS fingerprint (2026)',
    ciphers: 'TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES256-SHA:ECDHE-RSA-AES128-SHA:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA:AES128-SHA',
    ecdhCurve: 'X25519:P-256:P-384:P-521',
    sigalgs: 'ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512',
    alpnProtocols: ['h2', 'http/1.1'],
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
    isBuiltin: 1,
    status: 1,
    sort: 2,
  },
  {
    name: 'Safari 26 (macOS Tahoe)',
    description: 'Safari 26 on macOS Tahoe TLS fingerprint (2026)',
    ciphers: 'TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES256-SHA:ECDHE-RSA-AES128-SHA:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA:AES128-SHA',
    ecdhCurve: 'X25519:P-256:P-384:P-521',
    sigalgs: 'ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512',
    alpnProtocols: ['h2', 'http/1.1'],
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
    isBuiltin: 1,
    status: 1,
    sort: 3,
  },
  {
    name: 'Node.js 24.x',
    description: 'Node.js 24.x default TLS (OpenSSL defaults)',
    ciphers: null,
    ecdhCurve: 'X25519:P-256:P-384',
    sigalgs: null,
    alpnProtocols: ['http/1.1'],
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
    isBuiltin: 1,
    status: 1,
    sort: 4,
  },
]

@Injectable()
export class TlsFingerprintService extends AbstractTlsFingerprintService implements OnModuleInit {
  private readonly logger = new Logger(TlsFingerprintService.name)
  private profileCache = new Map<number, TlsFingerprintProfile>()
  private enabledProfiles: TlsFingerprintProfile[] = []
  private localVersion = 0

  constructor(
    @InjectRepository(TlsFingerprintProfile)
    private readonly repo: Repository<TlsFingerprintProfile>,
    @InjectRedis() private readonly redis: Redis,
  ) { super() }

  async onModuleInit() {
    await this.seedBuiltinProfiles()
    await this.reloadCache()
    this.subscribeChanges()
  }

  // ========== 缓存 ==========

  private async reloadCache() {
    // 先读版本号再 find：若 reload 期间发生新变更，localVersion 保持落后，由下次轮询追平，避免漏更新
    const version = Number(await this.redis.get(TlsFingerprintKeys.versionKey)) || 0
    const profiles = await tenantContext.runIgnore(() => this.repo.find())
    this.profileCache.clear()
    this.enabledProfiles = []
    for (const p of profiles) {
      this.profileCache.set(p.id, p)
      if (p.status === 1) this.enabledProfiles.push(p)
    }
    this.localVersion = version
    this.logger.log(`TLS 指纹配置缓存已加载: ${profiles.length} 个, ${this.enabledProfiles.length} 个启用`)
  }

  private subscribeChanges() {
    const sub = this.redis.duplicate()
    attachRedisConnLog(sub, 'tlsFingerprint')
    sub.subscribe(TlsFingerprintKeys.changedChannel).catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    sub.on('message', (channel) => {
      if (channel === TlsFingerprintKeys.changedChannel) {
        this.reloadCache().catch(e => this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
      }
    })
  }

  private async notifyChanged() {
    const version = await this.redis.incr(TlsFingerprintKeys.versionKey)
    await this.redis.publish(TlsFingerprintKeys.changedChannel, String(version))
  }

  // 版本轮询兜底：Pub/Sub 丢消息后最迟 60s 由版本号追平（与 relay_cache/proxy_pool 的兜底机制一致）
  @Interval(60_000)
  async syncVersion() {
    const version = Number(await this.redis.get(TlsFingerprintKeys.versionKey)) || 0
    if (version > this.localVersion) await this.reloadCache()
  }

  // ========== 热路径: TLS 选项解析 ==========

  private canRead(profile: TlsFingerprintProfile): boolean {
    if (!tenantContext.isEnabled() || tenantContext.isIgnore()) return true
    return profile.tenantId === tenantContext.getRequiredTenantId() || (profile.tenantId === 0 && profile.isBuiltin === 1)
  }

  private tenantWhere(): { tenantId?: number } {
    if (!tenantContext.isEnabled() || tenantContext.isIgnore()) return {}
    return { tenantId: tenantContext.getRequiredTenantId() }
  }

  toTlsConnectOptions(profileId?: number): Record<string, any> {
    if (!profileId || profileId === 0) return {}
    const available = profileId === -1 ? this.enabledProfiles.filter(p => this.canRead(p)) : []
    const profile = profileId === -1
      ? available[Math.floor(Math.random() * available.length)]
      : this.profileCache.get(profileId)
    if (!profile) return {}
    if (!this.canRead(profile)) throw bizError('NOT_FOUND')
    const opts: Record<string, any> = {}
    if (profile.ciphers) opts.ciphers = profile.ciphers
    if (profile.ecdhCurve) opts.ecdhCurve = profile.ecdhCurve
    if (profile.sigalgs) opts.sigalgs = profile.sigalgs
    if (profile.alpnProtocols) opts.ALPNProtocols = profile.alpnProtocols
    if (profile.minVersion) opts.minVersion = profile.minVersion
    if (profile.maxVersion) opts.maxVersion = profile.maxVersion
    return opts
  }

  // ========== CRUD ==========

  async findAll(): Promise<TlsFingerprintProfile[]> {
    const own = this.tenantWhere()
    return tenantContext.runIgnore(() => this.repo.find({ where: [own, { tenantId: 0, isBuiltin: 1 }], order: { sort: 'ASC', id: 'ASC' } }))
  }

  async findById(id: number): Promise<TlsFingerprintProfile | null> {
    const own = this.tenantWhere()
    return tenantContext.runIgnore(() => this.repo.findOne({ where: [{ id, ...own }, { id, tenantId: 0, isBuiltin: 1 }] }))
  }

  async create(dto: CreateTlsFingerprintProfileDto): Promise<TlsFingerprintProfile> {
    const now = new Date()
    const profile = this.repo.create({ ...dto, tenantId: tenantContext.getRequiredTenantId(), isBuiltin: 0, status: 1, sort: 0, createTime: now, updateTime: now })
    const saved = await this.repo.save(profile)
    await this.notifyChanged()
    return saved
  }

  async update(id: number, dto: UpdateTlsFingerprintProfileDto): Promise<TlsFingerprintProfile> {
    const existing = await this.repo.findOneBy({ id, ...this.tenantWhere() })
    if (!existing) throw bizError('NOT_FOUND')
    await this.repo.update({ id, ...this.tenantWhere() }, { ...dto, tenantId: existing.tenantId, id, updateTime: new Date() })
    await this.notifyChanged()
    return this.findById(id)
  }

  async remove(id: number): Promise<void> {
    const profile = await this.repo.findOneBy({ id, ...this.tenantWhere() })
    if (!profile) throw bizError('NOT_FOUND')
    if (profile.isBuiltin === 1) throw bizError('FORBIDDEN')
    await this.repo.delete({ id, ...this.tenantWhere() })
    await this.notifyChanged()
  }

  // ========== 测试 ==========

  async testProfile(host: string, port: number, profileId?: number): Promise<{ protocol: string; cipher: string; authorized: boolean; error?: string }> {
    const cleanHost = String(host || '').trim().replace(/^\[|\]$/g, '')
    if (!cleanHost || /[\s/?#@\\]/.test(cleanHost)) {
      throw new ApiException('无效的目标主机名')
    }
    if (!Number.isInteger(port) || port < 1 || port > 65535) {
      throw new ApiException('端口号必须在 1-65535 之间')
    }
    try {
      await validateTargetHostname(cleanHost)
    } catch (err) {
      if (err instanceof SsrfBlockedError) {
        throw new ApiException(err.message)
      }
      throw err
    }

    const fpOpts = this.toTlsConnectOptions(profileId)
    return new Promise((resolve) => {
      const socket = tls.connect({
        host: cleanHost,
        port,
        servername: isIP(cleanHost) ? undefined : cleanHost,
        rejectUnauthorized: false,
        lookup: createSafeLookup(),
        ...fpOpts,
      }, () => {
        const cipher = socket.getCipher()
        const protocol = socket.getProtocol()
        resolve({
          protocol: protocol ?? 'unknown',
          cipher: cipher ? `${cipher.name} (${cipher.standardName})` : 'unknown',
          authorized: socket.authorized,
        })
        socket.destroy()
      })
      socket.on('error', (err) => {
        resolve({ protocol: 'error', cipher: 'error', authorized: false, error: err.message })
      })
      socket.setTimeout(10_000, () => {
        resolve({ protocol: 'timeout', cipher: 'timeout', authorized: false, error: 'Connection timeout' })
        socket.destroy()
      })
    })
  }

  // ========== 种子 ==========

  private async seedBuiltinProfiles() {
    const existing = await this.repo.count({ where: { isBuiltin: 1, tenantId: 0 } })
    if (existing > 0) return
    const now = new Date()
    const profiles = BUILTIN_PROFILES.map(seed => this.repo.create({ ...seed, tenantId: 0, createTime: now, updateTime: now }))
    await this.repo.manager.createQueryBuilder().insert().into(this.repo.target).values(profiles).execute()
    this.logger.log(`已插入 ${BUILTIN_PROFILES.length} 个内置 TLS 指纹配置`)
  }

  getMemoryMapSizes(): Array<{ name: string; size: number }> {
    return [{ name: 'tlsFingerprintProfiles', size: this.profileCache.size }]
  }
}
