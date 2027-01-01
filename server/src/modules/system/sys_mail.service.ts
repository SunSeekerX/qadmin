import { Injectable, Logger } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { isMaskedOrEmpty } from 'src/common/sensitive'
import { optionalRequire } from 'src/common/optional_require'
import * as dtos from './system.dto'
import { SysMailAccount, SysMailTemplate, SysMailLog } from './system.entities'

export interface MailSendResult {
  success: boolean
  error?: string
}

const mailLog = new Logger('MailSender')

const sendMail = async (
  account: SysMailAccount,
  to: string,
  subject: string,
  html: string,
  nickname?: string,
): Promise<MailSendResult> => {
  try {
    const nodemailer = optionalRequire('nodemailer')
    const transporter = nodemailer.createTransport({
      host: account.host,
      port: account.port,
      secure: account.ssl === '1',
      auth: { user: account.username, pass: account.password },
    })
    const from = nickname ? `"${nickname}" <${account.mail}>` : account.mail
    await transporter.sendMail({ from, to, subject, html })
    return { success: true }
  } catch (e) {
    mailLog.warn(e instanceof Error ? (e.stack || e.message) : String(e))
    return { success: false, error: String(e?.message ?? e) }
  }
}

const render = (content: string, params?: Record<string, any>): string => {
  if (!params) return content
  return content.replace(/\{(\w+)\}/g, (_match, key) => (params[key] !== undefined ? String(params[key]) : `{${key}}`))
}

@Injectable()
export class MailService {
  constructor(
    @InjectRepository(SysMailAccount) private readonly accountRepository: Repository<SysMailAccount>,
    @InjectRepository(SysMailTemplate) private readonly templateRepository: Repository<SysMailTemplate>,
    @InjectRepository(SysMailLog) private readonly mailLogRepository: Repository<SysMailLog>,
  ) {}

  /* 按模板编码发邮件，落发送日志，返回结果 */
  async send(to: string, templateCode: string, params?: Record<string, any>): Promise<MailSendResult> {
    const template = await this.templateRepository.findOneBy({ code: templateCode, status: '0' })
    if (!template) throw new ApiException('邮件模板不存在或已停用')
    const account = await this.accountRepository.findOneBy({ id: template.accountId, status: '0' })
    if (!account) throw new ApiException('邮箱账号不存在或已停用')
    const title = render(template.title, params)
    const content = render(template.content, params)
    const log = new SysMailLog()
    log.accountId = account.id
    log.templateId = template.id
    log.templateCode = templateCode
    log.toMail = to
    log.title = title
    log.content = content
    log.createTime = new Date()
    const result = await sendMail(account, to, title, content, template.nickname)
    log.sendStatus = result.success ? '1' : '2'
    log.errorMsg = (result.error || '').slice(0, 512)
    await this.mailLogRepository.insert(log)
    return result
  }

  // ========== 账号 ==========

  async addAccount(dto: dtos.ReqAddSysMailAccountDto) {
    const account = Object.assign(new SysMailAccount(), dto)
    account.createTime = account.updateTime = new Date()
    await this.accountRepository.save(account)
  }

  async updateAccount(dto: dtos.ReqUpdateSysMailAccountDto) {
    const exist = await this.accountRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('账号不存在')
    await this.accountRepository.update(
      { id: dto.id },
      { name: dto.name, mail: dto.mail, username: dto.username, password: isMaskedOrEmpty(dto.password) ? exist.password : dto.password, host: dto.host, port: dto.port, ssl: dto.ssl, status: dto.status, updateTime: new Date() },
    )
  }

  async deleteAccount(idArr: number[]) {
    await this.accountRepository.delete({ id: In(idArr) })
  }

  async accountList(dto: dtos.ReqSysMailAccountListDto): Promise<PaginatedDto<SysMailAccount>> {
    const where: FindOptionsWhere<SysMailAccount> = {}
    if (dto.mail) where.mail = Like(`%${dto.mail}%`)
    if (dto.status) where.status = dto.status
    const result = await this.accountRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  accountEnabledList() {
    return this.accountRepository.find({ select: { id: true, name: true, mail: true }, where: { status: '0' }, order: { createTime: 1 } })
  }

  findAccountById(id: number) {
    return this.accountRepository.findOneBy({ id })
  }

  // ========== 模板 ==========

  async addTemplate(dto: dtos.ReqAddSysMailTemplateDto) {
    const exist = await this.templateRepository.findOneBy({ code: dto.code })
    if (exist) throw new ApiException('模板编码已存在')
    const template = Object.assign(new SysMailTemplate(), dto)
    template.createTime = template.updateTime = new Date()
    await this.templateRepository.save(template)
  }

  async updateTemplate(dto: dtos.ReqUpdateSysMailTemplateDto) {
    const exist = await this.templateRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('模板不存在')
    await this.templateRepository.update(
      { id: dto.id },
      { code: dto.code, name: dto.name, nickname: dto.nickname, title: dto.title, content: dto.content, accountId: dto.accountId, status: dto.status, updateTime: new Date() },
    )
  }

  async deleteTemplate(idArr: number[]) {
    await this.templateRepository.delete({ id: In(idArr) })
  }

  async templateList(dto: dtos.ReqSysMailTemplateListDto): Promise<PaginatedDto<SysMailTemplate>> {
    const where: FindOptionsWhere<SysMailTemplate> = {}
    if (dto.code) where.code = Like(`%${dto.code}%`)
    if (dto.status) where.status = dto.status
    const result = await this.templateRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  findTemplateById(id: number) {
    return this.templateRepository.findOneBy({ id })
  }

  // ========== 日志 ==========

  async logList(dto: dtos.ReqSysMailLogListDto): Promise<PaginatedDto<SysMailLog>> {
    const where: FindOptionsWhere<SysMailLog> = {}
    if (dto.toMail) where.toMail = Like(`%${dto.toMail}%`)
    if (dto.sendStatus) where.sendStatus = dto.sendStatus
    const result = await this.mailLogRepository.findAndCount({ where, order: { id: 'DESC' }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }
}
