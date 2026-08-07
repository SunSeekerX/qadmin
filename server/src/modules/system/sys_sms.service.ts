import { Injectable, Logger } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { isMaskedOrEmpty } from 'src/common/sensitive'
import { createSmsSender, SmsSendResult } from './sys_sms_sender'
import * as dtos from './system.dto'
import { SysSmsChannel, SysSmsTemplate, SysSmsLog } from './system.entities'

const render = (content: string, params?: Record<string, any>): string => {
  if (!params) return content
  return content.replace(/\{(\w+)\}/g, (_match, key) => (params[key] !== undefined ? String(params[key]) : `{${key}}`))
}

@Injectable()
export class SmsService {
  // this.logger 原先被 catch 里的 warn 调用但从未定义（同 LoginService/SharedService 同款问题）
  private readonly logger = new Logger(SmsService.name)

  constructor(
    @InjectRepository(SysSmsChannel) private readonly channelRepository: Repository<SysSmsChannel>,
    @InjectRepository(SysSmsTemplate) private readonly templateRepository: Repository<SysSmsTemplate>,
    @InjectRepository(SysSmsLog) private readonly smsLogRepository: Repository<SysSmsLog>,
  ) {}

  /* 按模板编码发短信，落发送日志，返回结果（供登录验证码等业务调用） */
  async sendSms(mobile: string, templateCode: string, params?: Record<string, any>): Promise<SmsSendResult> {
    const template = await this.templateRepository.findOneBy({ code: templateCode, status: '0' })
    if (!template) throw new ApiException('短信模板不存在或已停用')
    const channel = await this.channelRepository.findOneBy({ id: template.channelId, status: '0' })
    if (!channel) throw new ApiException('短信渠道不存在或已停用')
    const content = render(template.content, params)
    const log = new SysSmsLog()
    log.channelId = channel.id
    log.templateId = template.id
    log.templateCode = templateCode
    log.mobile = mobile
    log.content = content
    log.params = params ? JSON.stringify(params) : null
    log.createTime = new Date()
    let result: SmsSendResult
    try {
      result = await createSmsSender(channel.code).send(channel, mobile, content, template.apiTemplateId, params || {})
    } catch (e) {
      this.logger.warn(e instanceof Error ? (e.stack || e.message) : String(e))
      result = { success: false, error: String(e?.message ?? e) }
    }
    log.sendStatus = result.success ? '1' : '2'
    log.errorMsg = (result.error || '').slice(0, 512)
    await this.smsLogRepository.insert(log)
    return result
  }

  // ========== 渠道 ==========

  async addChannel(dto: dtos.ReqAddSysSmsChannelDto) {
    const channel = Object.assign(new SysSmsChannel(), dto)
    channel.createTime = channel.updateTime = new Date()
    await this.channelRepository.save(channel)
  }

  async updateChannel(dto: dtos.ReqUpdateSysSmsChannelDto) {
    const exist = await this.channelRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('渠道不存在')
    await this.channelRepository.update(
      { id: dto.id },
      {
        signature: dto.signature, code: dto.code, apiUrl: dto.apiUrl,
        // 出参已打码：留空或回传打码值时保持原密钥不覆盖
        apiKey: isMaskedOrEmpty(dto.apiKey) ? exist.apiKey : dto.apiKey,
        apiSecret: isMaskedOrEmpty(dto.apiSecret) ? exist.apiSecret : dto.apiSecret,
        status: dto.status, updateTime: new Date(),
      },
    )
  }

  async deleteChannel(idArr: number[]) {
    await this.channelRepository.delete({ id: In(idArr) })
  }

  async channelList(dto: dtos.ReqSysSmsChannelListDto): Promise<PaginatedDto<SysSmsChannel>> {
    const where: FindOptionsWhere<SysSmsChannel> = {}
    if (dto.signature) where.signature = Like(`%${dto.signature}%`)
    if (dto.status) where.status = dto.status
    const result = await this.channelRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  channelEnabledList() {
    return this.channelRepository.find({ select: { id: true, signature: true, code: true }, where: { status: '0' }, order: { createTime: 1 } })
  }

  findChannelById(id: number) {
    return this.channelRepository.findOneBy({ id })
  }

  // ========== 模板 ==========

  async addTemplate(dto: dtos.ReqAddSysSmsTemplateDto) {
    const exist = await this.templateRepository.findOneBy({ code: dto.code })
    if (exist) throw new ApiException('模板编码已存在')
    const template = Object.assign(new SysSmsTemplate(), dto)
    template.createTime = template.updateTime = new Date()
    await this.templateRepository.save(template)
  }

  async updateTemplate(dto: dtos.ReqUpdateSysSmsTemplateDto) {
    const exist = await this.templateRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('模板不存在')
    await this.templateRepository.update(
      { id: dto.id },
      { code: dto.code, name: dto.name, content: dto.content, apiTemplateId: dto.apiTemplateId, channelId: dto.channelId, status: dto.status, updateTime: new Date() },
    )
  }

  async deleteTemplate(idArr: number[]) {
    await this.templateRepository.delete({ id: In(idArr) })
  }

  async templateList(dto: dtos.ReqSysSmsTemplateListDto): Promise<PaginatedDto<SysSmsTemplate>> {
    const where: FindOptionsWhere<SysSmsTemplate> = {}
    if (dto.code) where.code = Like(`%${dto.code}%`)
    if (dto.status) where.status = dto.status
    const result = await this.templateRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  findTemplateById(id: number) {
    return this.templateRepository.findOneBy({ id })
  }

  // ========== 日志 ==========

  async logList(dto: dtos.ReqSysSmsLogListDto): Promise<PaginatedDto<SysSmsLog>> {
    const where: FindOptionsWhere<SysSmsLog> = {}
    if (dto.mobile) where.mobile = Like(`%${dto.mobile}%`)
    if (dto.sendStatus) where.sendStatus = dto.sendStatus
    const result = await this.smsLogRepository.findAndCount({ where, order: { id: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }
}
