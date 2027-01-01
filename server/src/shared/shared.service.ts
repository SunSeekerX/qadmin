import { Injectable, Logger } from '@nestjs/common'
import { nanoid } from 'nanoid'
import { Request } from 'express'
import * as iconv from 'iconv-lite'
import { isIP } from 'net'

import { loggedFetch } from 'src/common/http_logger'
import { env } from 'src/common/env'
import { isPrivateIp } from 'src/common/ssrf_guard'

@Injectable()
export class SharedService {
  // this.logger 原先被 catch 里的 warn 调用但从未定义（同 LoginService/SmsService 同款问题）
  private readonly logger = new Logger(SharedService.name)

  /**
   * 构造树型结构数据
   */
  public handleTree(data: any[], id?: string, parentId?: string, children?: string) {
    const config = {
      id: id || 'id',
      parentId: parentId || 'parentId',
      childrenList: children || 'children',
    }

    const childrenListMap = {}
    const nodeIds = {}
    const tree = []

    for (const d of data) {
      const parentId = d[config.parentId]
      if (childrenListMap[parentId] == null) {
        childrenListMap[parentId] = []
      }
      nodeIds[d[config.id]] = d
      childrenListMap[parentId].push(d)
    }

    for (const d of data) {
      const parentId = d[config.parentId]
      if (nodeIds[parentId] == null) {
        tree.push(d)
      }
    }

    for (const t of tree) {
      adaptToChildrenList(t)
    }

    function adaptToChildrenList(o) {
      if (childrenListMap[o[config.id]] !== null) {
        o[config.childrenList] = childrenListMap[o[config.id]]
      }
      if (o[config.childrenList]) {
        for (const c of o[config.childrenList]) {
          adaptToChildrenList(c)
        }
      }
    }
    return tree
  }

  /* 获取请求IP */
  getReqIP(req: Request): string {
    return (
      // 判断是否有反向代理 IP
      (
        (req.headers['x-forwarded-for'] as string) ||
        // 判断后端的 socket 的 IP
        req.socket.remoteAddress ||
        ''
      ).replace('::ffff:', '')
    )
  }

  /* 通过ip获取地理位置 */
  async getLocation(ip: string) {
    if (!isIP(ip)) return '未知'
    if (isPrivateIp(ip)) return '内网IP'
    if (!env.ipLocationEnable) return '未知'
    try {
      const resp = await loggedFetch(
        `https://whois.pconline.com.cn/ipJson.jsp?ip=${encodeURIComponent(ip)}&json=true`,
        { redirect: 'error' },
        { label: 'ip_location', compact: true },
      )
      if (!resp.ok) return '未知'
      const buf = Buffer.from(await resp.arrayBuffer())
      const data = JSON.parse(iconv.decode(buf, 'gbk'))
      return data.pro + ' ' + data.city
    } catch (error) {
      this.logger.warn(error instanceof Error ? (error.stack || error.message) : String(error))
      return '未知'
    }
  }

  /**
   * @description: 生成一个UUID
   * @param {*}
   * @return {*}
   */
  generateUUID(): string {
    return nanoid()
  }
}
