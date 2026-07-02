import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import { isMaskedOrEmpty } from 'src/common/sensitive'
import { loggedFetch } from 'src/common/http_logger'
import * as dtos from './system.dto'
import { SysSocialClient, SysSocialUser, SysSocialUserBind } from './system.entities'

@Injectable()
export class SocialService {
  constructor(
    @InjectRepository(SysSocialClient) private readonly clientRepository: Repository<SysSocialClient>,
    @InjectRepository(SysSocialUser) private readonly socialUserRepository: Repository<SysSocialUser>,
    @InjectRepository(SysSocialUserBind) private readonly bindRepository: Repository<SysSocialUserBind>,
  ) {}

  private async getClient(type: string): Promise<SysSocialClient> {
    const client = await this.clientRepository.findOneBy({ type, status: '0' })
    if (!client) throw new ApiException(`社交平台[${type}]未配置或已停用`)
    return client
  }

  /* 构建授权跳转地址 */
  async buildAuthorizeUrl(type: string, redirectUri: string, state?: string): Promise<string> {
    const client = await this.getClient(type)
    const params = new URLSearchParams({
      client_id: client.clientId,
      redirect_uri: redirectUri,
      response_type: 'code',
      scope: client.scope || '',
      state: state || '',
    })
    return `${client.authorizeUrl}?${params.toString()}`
  }

  /* 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2 流程，走统一 HTTP 封装） */
  async exchangeUser(type: string, code: string, redirectUri: string): Promise<SysSocialUser> {
    const client = await this.getClient(type)
    const tokenRes = await loggedFetch(
      client.tokenUrl,
      {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded', Accept: 'application/json' },
        body: new URLSearchParams({
          client_id: client.clientId,
          client_secret: client.clientSecret,
          code,
          grant_type: 'authorization_code',
          redirect_uri: redirectUri,
        }).toString(),
      },
      { label: 'OAuth2' },
    )
    const tokenJson: any = await tokenRes.json().catch(() => ({}))
    const accessToken = tokenJson.access_token
    if (!accessToken) throw new ApiException('获取访问令牌失败')

    const userRes = await loggedFetch(client.userInfoUrl, { headers: { Authorization: `Bearer ${accessToken}`, Accept: 'application/json' } }, { label: 'OAuth2' })
    const userInfo: any = await userRes.json().catch(() => ({}))
    const openid = String(userInfo[client.openidField] ?? '')
    if (!openid) throw new ApiException('获取社交用户标识失败')
    const nickname = String(userInfo[client.nicknameField] ?? '')
    const avatar = String(userInfo[client.avatarField] ?? '')

    let social = await this.socialUserRepository.findOneBy({ clientType: type, openid })
    if (social) {
      await this.socialUserRepository.update({ id: social.id }, { nickname, avatar, rawInfo: JSON.stringify(userInfo), updateTime: new Date() })
      social.nickname = nickname
      social.avatar = avatar
    } else {
      social = Object.assign(new SysSocialUser(), { clientType: type, openid, nickname, avatar, rawInfo: JSON.stringify(userInfo) })
      social.createTime = social.updateTime = new Date()
      social = await this.socialUserRepository.save(social)
    }
    return social
  }

  /* 社交登录：换取社交用户并解析其绑定的后台用户编号，未绑定返回 null */
  async resolveLoginUser(type: string, code: string, redirectUri: string): Promise<number | null> {
    const social = await this.exchangeUser(type, code, redirectUri)
    const bind = await this.bindRepository.findOneBy({ clientType: type, socialUserId: social.id })
    return bind ? bind.userId : null
  }

  /* 绑定第三方账号到当前用户 */
  async bind(userId: number, type: string, code: string, redirectUri: string) {
    const social = await this.exchangeUser(type, code, redirectUri)
    const exist = await this.bindRepository.findOneBy({ clientType: type, socialUserId: social.id })
    if (exist && exist.userId !== userId) throw new ApiException('该社交账号已绑定其他用户')
    if (exist) return
    const bind = Object.assign(new SysSocialUserBind(), { userId, clientType: type, socialUserId: social.id })
    bind.createTime = bind.updateTime = new Date()
    await this.bindRepository.save(bind)
  }

  /* 解绑 */
  async unbind(userId: number, type: string) {
    await this.bindRepository.delete({ userId, clientType: type })
  }

  /* 我的绑定列表 */
  myBinds(userId: number) {
    return this.bindRepository.find({ where: { userId } })
  }

  // ========== 客户端配置 ==========

  async addClient(dto: dtos.ReqAddSysSocialClientDto) {
    const client = Object.assign(new SysSocialClient(), dto)
    client.createTime = client.updateTime = new Date()
    await this.clientRepository.save(client)
  }

  async updateClient(dto: dtos.ReqUpdateSysSocialClientDto) {
    const exist = await this.clientRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('客户端配置不存在')
    const { id, ...rest } = dto
    // 出参已打码：clientSecret 留空或回传打码值时保持原值不覆盖
    rest.clientSecret = isMaskedOrEmpty(rest.clientSecret) ? exist.clientSecret : rest.clientSecret
    await this.clientRepository.update({ id }, { ...rest, updateTime: new Date() })
  }

  async deleteClient(idArr: number[]) {
    await this.clientRepository.delete({ id: In(idArr) })
  }

  async clientList(dto: dtos.ReqSysSocialClientListDto): Promise<PaginatedDto<SysSocialClient>> {
    const where: FindOptionsWhere<SysSocialClient> = {}
    if (dto.name) where.name = Like(`%${dto.name}%`)
    if (dto.status) where.status = dto.status
    const result = await this.clientRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  findClientById(id: number) {
    return this.clientRepository.findOneBy({ id })
  }
}
