import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import * as path from 'path'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { DateTime } from 'src/common/libs'
import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { isMaskedOrEmpty } from 'src/common/sensitive'
import { SharedService } from 'src/shared/shared.service'
import { createStorage, StorageConfig } from 'src/shared/file_storage'
import * as dtos from './infra.dto'
import { InfraFileConfig, InfraFileRecord } from './infra.entities'

interface UploadFile {
  originalname: string
  buffer: Buffer
  mimetype: string
  size: number
}

@Injectable()
export class FileService {
  // L1 缓存主配置，配置变更时清空
  private masterCache: InfraFileConfig | null = null

  constructor(
    @InjectRepository(InfraFileConfig) private readonly configRepository: Repository<InfraFileConfig>,
    @InjectRepository(InfraFileRecord) private readonly fileRepository: Repository<InfraFileRecord>,
    private readonly sharedService: SharedService,
  ) {}

  async getMasterConfig(): Promise<InfraFileConfig> {
    if (!this.masterCache) this.masterCache = await this.configRepository.findOneBy({ master: '1' })
    if (!this.masterCache) throw new ApiException('未配置主文件存储，请先在文件配置中设置主配置')
    return this.masterCache
  }

  /* 上传：走主配置，按日期+UUID 生成 key，落存储 + 记录 */
  async upload(file: UploadFile): Promise<InfraFileRecord> {
    if (!file) throw new ApiException('未接收到上传文件')
    const config = await this.getMasterConfig()
    const storage = createStorage(config.storage, config.config)
    const ext = path.extname(file.originalname)
    const storagePath = `${DateTime.now().toFormat('yyyy/MM/dd')}/${this.sharedService.generateUUID()}${ext}`
    const url = await storage.upload(storagePath, file.buffer, file.mimetype)
    const record = new InfraFileRecord()
    record.configId = config.id
    record.name = file.originalname
    record.path = storagePath
    record.url = url
    record.type = file.mimetype
    record.size = file.size
    record.createTime = record.updateTime = new Date()
    await this.fileRepository.save(record)
    return record
  }

  /* 下载：取记录对应存储的内容 */
  async getContent(id: number): Promise<{ record: InfraFileRecord; content: Buffer }> {
    const record = await this.fileRepository.findOneBy({ id })
    if (!record) throw new ApiException('文件不存在')
    const config = await this.configRepository.findOneBy({ id: record.configId })
    if (!config) throw new ApiException('文件存储配置不存在')
    const storage = createStorage(config.storage, config.config)
    const content = await storage.getContent(record.path)
    return { record, content }
  }

  async fileList(dto: dtos.ReqInfraFileListDto): Promise<PaginatedDto<InfraFileRecord>> {
    const where: FindOptionsWhere<InfraFileRecord> = {}
    if (dto.name) where.name = Like(`%${dto.name}%`)
    const result = await this.fileRepository.findAndCount({ where, order: { id: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  /* 删除文件：先删存储再删记录 */
  async deleteFile(idArr: number[]) {
    const records = await this.fileRepository.findBy({ id: In(idArr) })
    const configIds = [...new Set(records.map((row) => row.configId))]
    const configs = await this.configRepository.findBy({ id: In(configIds) })
    const configMap = new Map(configs.map((config) => [config.id, config]))
    for (const record of records) {
      const config = configMap.get(record.configId)
      if (config) await createStorage(config.storage, config.config).delete(record.path)
    }
    await this.fileRepository.delete({ id: In(idArr) })
  }

  // ========== 存储配置 ==========

  async addConfig(dto: dtos.ReqAddInfraFileConfigDto) {
    const config = Object.assign(new InfraFileConfig(), dto)
    config.master = dto.master ?? '0'
    config.createTime = config.updateTime = new Date()
    await this.configRepository.save(config)
    this.masterCache = null
  }

  async updateConfig(dto: dtos.ReqUpdateInfraFileConfigDto) {
    const exist = await this.configRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('存储配置不存在')
    // config 内密钥子键留空/打码值时保持原值不覆盖
    const config = this.mergeConfigSecrets(dto.config, exist.config)
    await this.configRepository.update(
      { id: dto.id },
      { name: dto.name, storage: dto.storage, config, master: dto.master, updateTime: new Date() },
    )
    this.masterCache = null
  }

  /* 设为主配置：清掉其他主标记，仅此一个为主 */
  async setMaster(id: number) {
    const exist = await this.configRepository.findOneBy({ id })
    if (!exist) throw new ApiException('存储配置不存在')
    await this.configRepository.update({ master: '1' }, { master: '0', updateTime: new Date() })
    await this.configRepository.update({ id }, { master: '1', updateTime: new Date() })
    this.masterCache = null
  }

  async deleteConfig(idArr: number[]) {
    await this.configRepository.delete({ id: In(idArr) })
    this.masterCache = null
  }

  async configList(dto: dtos.ReqInfraFileConfigListDto): Promise<PaginatedDto<InfraFileConfig>> {
    const where: FindOptionsWhere<InfraFileConfig> = {}
    if (dto.name) where.name = Like(`%${dto.name}%`)
    const result = await this.configRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    // 出参打码 config 内密钥子键(accessKey/secretKey/password)，endpoint/bucket 等仍可见
    const rows = result[0].map((row) => ({ ...row, config: this.maskConfig(row.config) }))
    return { rows, total: result[1] }
  }

  // config 内密钥子键出参打码（不影响 endpoint/bucket/host 等可见字段）
  private maskConfig(config: StorageConfig): StorageConfig {
    if (!config) return config
    const masked = { ...config }
    if (masked.accessKey) masked.accessKey = '******'
    if (masked.secretKey) masked.secretKey = '******'
    if (masked.password) masked.password = '******'
    return masked
  }

  // 更新时 config 内密钥子键若留空/打码值，保持原值不覆盖
  private mergeConfigSecrets(incoming: StorageConfig, existing: StorageConfig): StorageConfig {
    const merged = { ...incoming }
    if (isMaskedOrEmpty(merged.accessKey)) merged.accessKey = existing?.accessKey
    if (isMaskedOrEmpty(merged.secretKey)) merged.secretKey = existing?.secretKey
    if (isMaskedOrEmpty(merged.password)) merged.password = existing?.password
    return merged
  }
}
