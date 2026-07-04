import { randomUUID } from 'crypto'
import * as fs from 'fs'
import * as path from 'path'
import { Readable, Writable } from 'stream'
import { Logger } from '@nestjs/common'

import { DateTime } from 'src/common/libs'
import { optionalRequire } from 'src/common/optional_require'

// 文件存储抽象，等价芋道 FileClient
// local：本地磁盘；s3：S3 兼容（AWS S3 / MinIO / 阿里云 OSS / 腾讯云 COS / 七牛 等 S3 网关）；
// ftp / sftp：远程文件服务器

export interface FileStorage {
  upload(storagePath: string, content: Buffer, mime: string): Promise<string>
  delete(storagePath: string): Promise<void>
  getContent(storagePath: string): Promise<Buffer>
}

export interface StorageConfig {
  basePath?: string
  domain?: string
  endpoint?: string
  region?: string
  bucket?: string
  accessKey?: string
  secretKey?: string
  // ftp / sftp
  host?: string
  port?: number
  username?: string
  password?: string
  // 仅 ftp：放开 basic-ftp v6 默认拦截的 separate transfer host（PASV 数据连接落不同主机/IP），缺省 false 跟随 v6 安全默认
  allowSeparateTransferHost?: boolean
}

const storageLog = new Logger('FileStorage')

// 拼接远程路径：basePath + storagePath（POSIX 风格）
const joinPosix = (basePath: string | undefined, storagePath: string): string => {
  const base = (basePath || '').replace(/\/+$/, '')
  const rel = storagePath.replace(/^\/+/, '')
  return base ? `${base}/${rel}` : rel
}

// 拼接访问 URL：domain + storagePath
const buildUrl = (config: StorageConfig, storagePath: string): string =>
  `${(config.domain || '').replace(/\/+$/, '')}/${storagePath}`

class LocalStorage implements FileStorage {
  constructor(private readonly config: StorageConfig) {}
  async upload(storagePath: string, content: Buffer, _mime: string): Promise<string> {
    const full = path.join(this.config.basePath || '', storagePath)
    await fs.promises.mkdir(path.dirname(full), { recursive: true })
    await fs.promises.writeFile(full, content)
    return `${this.config.domain || ''}/${storagePath}`.replace(/\\/g, '/')
  }
  async delete(storagePath: string): Promise<void> {
    await fs.promises.unlink(path.join(this.config.basePath || '', storagePath)).catch((e) => storageLog.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
  }
  getContent(storagePath: string): Promise<Buffer> {
    return fs.promises.readFile(path.join(this.config.basePath || '', storagePath))
  }
}

class S3Storage implements FileStorage {
  private client: any
  constructor(private readonly config: StorageConfig) {
    const { S3Client } = optionalRequire('@aws-sdk/client-s3')
    this.client = new S3Client({
      endpoint: config.endpoint,
      region: config.region || 'us-east-1',
      credentials: { accessKeyId: config.accessKey, secretAccessKey: config.secretKey },
      forcePathStyle: true,
    })
  }
  async upload(storagePath: string, content: Buffer, mime: string): Promise<string> {
    const { PutObjectCommand } = optionalRequire('@aws-sdk/client-s3')
    await this.client.send(new PutObjectCommand({ Bucket: this.config.bucket, Key: storagePath, Body: content, ContentType: mime }))
    const base = this.config.domain || `${this.config.endpoint}/${this.config.bucket}`
    return `${base}/${storagePath}`
  }
  async delete(storagePath: string): Promise<void> {
    const { DeleteObjectCommand } = optionalRequire('@aws-sdk/client-s3')
    await this.client.send(new DeleteObjectCommand({ Bucket: this.config.bucket, Key: storagePath }))
  }
  async getContent(storagePath: string): Promise<Buffer> {
    const { GetObjectCommand } = optionalRequire('@aws-sdk/client-s3')
    const res = await this.client.send(new GetObjectCommand({ Bucket: this.config.bucket, Key: storagePath }))
    return Buffer.from(await res.Body.transformToByteArray())
  }
}

// FTP 存储（依赖 basic-ftp，未安装时按需报错）。每次操作开/关一个连接，避免共享连接状态。
class FtpStorage implements FileStorage {
  constructor(private readonly config: StorageConfig) {}
  private async run<T>(fn: (client: any) => Promise<T>): Promise<T> {
    const ftp = optionalRequire('basic-ftp')
    // basic-ftp v6 默认拦截 separate transfer host（防 FTP bounce/SSRF：恶意 FTP 可把数据连接导向任意内网 host:port）
    // config 是后台可改的存储配置（不可信边界），仅该条显式置 true 才放开，缺省 false 跟随 v6 安全默认 [人工决策-2026-06-15 09:24:10]
    const client = new ftp.Client(undefined, { allowSeparateTransferHost: this.config.allowSeparateTransferHost === true })
    try {
      await client.access({
        host: this.config.host,
        port: Number(this.config.port) || 21,
        user: this.config.username,
        password: this.config.password,
        secure: false,
      })
      return await fn(client)
    } finally {
      client.close()
    }
  }
  upload(storagePath: string, content: Buffer, _mime: string): Promise<string> {
    return this.run(async (client) => {
      const remote = joinPosix(this.config.basePath, storagePath)
      await client.ensureDir(path.posix.dirname(remote)) // 创建并切入目录
      await client.uploadFrom(Readable.from(content), path.posix.basename(remote))
      return buildUrl(this.config, storagePath)
    })
  }
  delete(storagePath: string): Promise<void> {
    return this.run((client) => client.remove(joinPosix(this.config.basePath, storagePath)))
  }
  getContent(storagePath: string): Promise<Buffer> {
    return this.run(async (client) => {
      const chunks: Buffer[] = []
      const sink = new Writable({
        write(chunk, _enc, cb) {
          chunks.push(Buffer.from(chunk))
          cb()
        },
      })
      await client.downloadTo(sink, joinPosix(this.config.basePath, storagePath))
      return Buffer.concat(chunks)
    })
  }
}

// SFTP 存储（依赖 ssh2-sftp-client）。
class SftpStorage implements FileStorage {
  constructor(private readonly config: StorageConfig) {}
  private newClient(): any {
    const mod = optionalRequire('ssh2-sftp-client')
    const Ctor = mod.default || mod
    return new Ctor()
  }
  private connectOptions() {
    return { host: this.config.host, port: Number(this.config.port) || 22, username: this.config.username, password: this.config.password }
  }
  async upload(storagePath: string, content: Buffer, _mime: string): Promise<string> {
    const sftp = this.newClient()
    try {
      await sftp.connect(this.connectOptions())
      const remote = joinPosix(this.config.basePath, storagePath)
      await sftp.mkdir(path.posix.dirname(remote), true)
      await sftp.put(content, remote)
      return buildUrl(this.config, storagePath)
    } finally {
      await sftp.end().catch((e: unknown) => storageLog.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }
  async delete(storagePath: string): Promise<void> {
    const sftp = this.newClient()
    try {
      await sftp.connect(this.connectOptions())
      await sftp.delete(joinPosix(this.config.basePath, storagePath))
    } finally {
      await sftp.end().catch((e: unknown) => storageLog.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }
  async getContent(storagePath: string): Promise<Buffer> {
    const sftp = this.newClient()
    try {
      await sftp.connect(this.connectOptions())
      return (await sftp.get(joinPosix(this.config.basePath, storagePath))) as Buffer
    } finally {
      await sftp.end().catch((e: unknown) => storageLog.warn(e instanceof Error ? (e.stack || e.message) : String(e)))
    }
  }
}

// 按存储类型创建策略实例
export const createStorage = (storage: string, config: StorageConfig): FileStorage => {
  if (storage === 's3') return new S3Storage(config)
  if (storage === 'ftp') return new FtpStorage(config)
  if (storage === 'sftp') return new SftpStorage(config)
  return new LocalStorage(config)
}

// [人工决策-2026-06-27 00:28:14] 用户态上传（common/upload + 头像）统一走此本地落盘函数，不走 infra FileService——SystemModule→InfraModule 会成循环依赖，且用户态上传无需进 file 管理表；infra/file 仍用 FileService 管理可配置存储
// 落盘到 uploadDir，按 日期/UUID 生成 key，返回 /upload 前缀的可访问路径（配合 main.ts 静态托管）
export const saveLocalUpload = async (
  file: { originalname: string; buffer: Buffer; mimetype: string },
  uploadDir: string,
): Promise<string> => {
  // 优先用原文件名后缀；无后缀（如裁剪 Blob，originalname=blob）时按 mimetype 兜底，避免落盘无扩展名 + nosniff 下浏览器无法正确渲染
  let ext = path.extname(file.originalname)
  if (!ext && file.mimetype) {
    const subtype = file.mimetype.split('/')[1]?.split('+')[0]
    if (subtype) ext = '.' + subtype
  }
  const storagePath = `${DateTime.now().toFormat('yyyy/MM/dd')}/${randomUUID()}${ext}`
  return createStorage('local', { basePath: uploadDir, domain: '/upload' }).upload(storagePath, file.buffer, file.mimetype)
}
