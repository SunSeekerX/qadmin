import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { appEvents } from 'src/common/app_events'
import * as dtos from './system.dto'
import { SysNotifyTemplate, SysNotifyMessage } from './system.entities'

// 纯函数：模板渲染，{key} 替换为 params[key]，缺失保留占位
const render = (content: string, params?: Record<string, string | number>): string => {
  if (!params) return content
  return content.replace(/\{(\w+)\}/g, (_match, key) => (params[key] !== undefined ? String(params[key]) : `{${key}}`))
}

@Injectable()
export class NotifyService {
  constructor(
    @InjectRepository(SysNotifyTemplate) private readonly templateRepository: Repository<SysNotifyTemplate>,
    @InjectRepository(SysNotifyMessage) private readonly messageRepository: Repository<SysNotifyMessage>,
  ) {}

  // ========== 发送（供其他业务调用） ==========

  /* 按模板编码向单个用户发站内信 */
  async send(code: string, userId: number, params?: Record<string, string | number>): Promise<void> {
    const template = await this.templateRepository.findOneBy({ code, status: '0' })
    if (!template) throw new ApiException(`通知模板[${code}]不存在或已停用`)
    const message = new SysNotifyMessage()
    message.userId = userId
    message.templateId = template.id
    message.templateCode = code
    message.templateNickname = template.nickname
    message.templateContent = render(template.content, params)
    message.templateType = template.type
    message.readStatus = '0'
    message.createTime = message.updateTime = new Date()
    await this.messageRepository.save(message)
    appEvents.emit('notify', { userId, content: message.templateContent })
  }

  /* 批量向多个用户发同一模板 */
  async sendBatch(code: string, userIdArr: number[], params?: Record<string, string | number>): Promise<void> {
    const template = await this.templateRepository.findOneBy({ code, status: '0' })
    if (!template) throw new ApiException(`通知模板[${code}]不存在或已停用`)
    const content = render(template.content, params)
    const now = new Date()
    const messages = userIdArr.map((userId) =>
      Object.assign(new SysNotifyMessage(), {
        userId,
        templateId: template.id,
        templateCode: code,
        templateNickname: template.nickname,
        templateContent: content,
        templateType: template.type,
        readStatus: '0',
        createTime: now,
        updateTime: now,
      }),
    )
    if (messages.length) await this.messageRepository.createQueryBuilder().insert().into(SysNotifyMessage).values(messages).execute()
    for (const userId of userIdArr) appEvents.emit('notify', { userId, content })
  }

  // ========== 我的消息 ==========

  async myList(userId: number, dto: dtos.ReqSysMyMessageListDto): Promise<PaginatedDto<SysNotifyMessage>> {
    const where: FindOptionsWhere<SysNotifyMessage> = { userId }
    if (dto.readStatus) where.readStatus = dto.readStatus
    const result = await this.messageRepository.findAndCount({ where, order: { id: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  unreadCount(userId: number) {
    return this.messageRepository.count({ where: { userId, readStatus: '0' } })
  }

  /* 标记已读（仅本人消息） */
  async markRead(userId: number, idArr: number[]) {
    await this.messageRepository.update({ id: In(idArr), userId, readStatus: '0' }, { readStatus: '1', readTime: new Date(), updateTime: new Date() })
  }

  /* 全部已读 */
  async markAllRead(userId: number) {
    await this.messageRepository.update({ userId, readStatus: '0' }, { readStatus: '1', readTime: new Date(), updateTime: new Date() })
  }

  /* 删除本人消息 */
  async deleteMessage(userId: number, idArr: number[]) {
    await this.messageRepository.delete({ id: In(idArr), userId })
  }

  // ========== 模板管理 ==========

  async addTemplate(dto: dtos.ReqAddSysNotifyTemplateDto) {
    const exist = await this.templateRepository.findOneBy({ code: dto.code })
    if (exist) throw new ApiException('模板编码已存在')
    const template = Object.assign(new SysNotifyTemplate(), dto)
    template.createTime = template.updateTime = new Date()
    await this.templateRepository.save(template)
  }

  async updateTemplate(dto: dtos.ReqUpdateSysNotifyTemplateDto) {
    const exist = await this.templateRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('模板不存在')
    await this.templateRepository.update(
      { id: dto.id },
      { name: dto.name, code: dto.code, nickname: dto.nickname, content: dto.content, type: dto.type, status: dto.status, updateTime: new Date() },
    )
  }

  async deleteTemplate(idArr: number[]) {
    await this.templateRepository.delete({ id: In(idArr) })
  }

  async templateList(dto: dtos.ReqSysNotifyTemplateListDto): Promise<PaginatedDto<SysNotifyTemplate>> {
    const where: FindOptionsWhere<SysNotifyTemplate> = {}
    if (dto.name) where.name = Like(`%${dto.name}%`)
    if (dto.code) where.code = Like(`%${dto.code}%`)
    if (dto.status) where.status = dto.status
    const result = await this.templateRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  findTemplateById(id: number) {
    return this.templateRepository.findOneBy({ id })
  }
}
