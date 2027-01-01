/*
https://docs.nestjs.com/providers#services
*/

import Redis from 'ioredis'
import { InjectRedis } from '@nestjs-modules/ioredis'
import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, Like, Repository } from 'typeorm'
import { UAParser } from 'ua-parser-js'
import { Request } from 'express'

import { DateTime } from 'src/common/libs'
import { bizDateRangeWhere } from 'src/common/env'
import { AdminKeys, AdminOnlineFields, SysRedisKeyTTL } from 'src/modules/sys_redis_keys'
import { PaginatedDto } from 'src/common/base_dto'
import { SysUser } from 'src/modules/system/system.entities'
import { SharedService } from 'src/shared/shared.service'
import { ReqMonLogininforDto, ReqMonOperLogDto } from './monitor.dto'
import { MonLogininfor, MonOperLog } from './monitor.entities'

const OPER_LOG_SORT_COLUMNS = new Map<string, string>([
  ['operId', 'operLog.operId'],
  ['title', 'operLog.title'],
  ['businessType', 'operLog.businessType'],
  ['method', 'operLog.method'],
  ['requestMethod', 'operLog.requestMethod'],
  ['operatorType', 'operLog.operatorType'],
  ['operName', 'operLog.operName'],
  ['deptName', 'operLog.deptName'],
  ['operUrl', 'operLog.operUrl'],
  ['operIp', 'operLog.operIp'],
  ['operLocation', 'operLog.operLocation'],
  ['status', 'operLog.status'],
  ['operTime', 'operLog.operTime'],
])

const LOGININFOR_SORT_COLUMNS = new Map<string, string>([
  ['infoId', 'logininfor.infoId'],
  ['userName', 'logininfor.userName'],
  ['ipaddr', 'logininfor.ipaddr'],
  ['loginLocation', 'logininfor.loginLocation'],
  ['browser', 'logininfor.browser'],
  ['os', 'logininfor.os'],
  ['status', 'logininfor.status'],
  ['msg', 'logininfor.msg'],
  ['loginTime', 'logininfor.loginTime'],
  ['riskScore', 'logininfor.riskScore'],
])

@Injectable()
export class LogService {
  constructor(
    @InjectRepository(MonLogininfor)
    private readonly logininforRepository: Repository<MonLogininfor>,
    @InjectRepository(MonOperLog)
    private readonly operLogRepository: Repository<MonOperLog>,
    @InjectRedis() private readonly redis: Redis,
    private readonly sharedService: SharedService,
  ) {}
  // 新增操作日志
  async addOperLog(operLog: MonOperLog) {
    return await this.operLogRepository.save(operLog)
  }

  //分页查询
  async operLogList(reqOperLogDto: ReqMonOperLogDto): Promise<PaginatedDto<MonOperLog>> {
    const where: FindOptionsWhere<MonOperLog> = {}
    if (reqOperLogDto.title) {
      where.title = Like(`%${reqOperLogDto.title}%`)
    }
    if (reqOperLogDto.operName) {
      where.operName = Like(`%${reqOperLogDto.operName}%`)
    }
    if (reqOperLogDto.businessType) {
      where.businessType = reqOperLogDto.businessType
    }
    if (reqOperLogDto.status) {
      where.status = reqOperLogDto.status
    }
    if (reqOperLogDto.params) {
      const range = bizDateRangeWhere(reqOperLogDto.params.beginTime, reqOperLogDto.params.endTime)
      if (range) where.operTime = range
    }
    const queryBuilder = this.operLogRepository.createQueryBuilder('operLog').where(where)
    const operSortExpr = reqOperLogDto.orderByColumn ? OPER_LOG_SORT_COLUMNS.get(reqOperLogDto.orderByColumn) : undefined
    if (operSortExpr) {
      // 后端排序（严格列白名单映射 + 方向白名单，非法列名忽略回退默认排序）
      const order: 'ASC' | 'DESC' = reqOperLogDto.isAsc === 'descending' ? 'DESC' : 'ASC'
      queryBuilder.orderBy(operSortExpr, order)
      if (operSortExpr !== 'operLog.operTime') {
        queryBuilder.addOrderBy('operLog.operTime', 'DESC')
      }
      if (operSortExpr !== 'operLog.operId') {
        queryBuilder.addOrderBy('operLog.operId', operSortExpr === 'operLog.operTime' ? order : 'DESC')
      }
    } else {
      queryBuilder.addOrderBy('operLog.operTime', 'DESC').addOrderBy('operLog.operId', 'DESC')
    }
    const result = await queryBuilder
      .skip(reqOperLogDto.skip)
      .take(reqOperLogDto.take)
      .getManyAndCount()
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 清除操作日志 */
  async deleteOperLog(operLogArr: string[] | number[]) {
    return this.operLogRepository.delete(operLogArr)
  }

  /* 清空操作日志 */
  async cleanOperLog() {
    return this.operLogRepository.createQueryBuilder('operLog').delete().execute()
  }

  /* 新增登录日志 */
  async addLogininfor(request: Request, msg: string, token?: string, sessionId?: string, jwtToken?: string) {
    const logininfor = new MonLogininfor()
    const { username } = request.body
    const { browser, os } = UAParser(request.headers['user-agent'] as string) //获取用户电脑信息
    logininfor.userName = username
    logininfor.ipaddr = this.sharedService.getReqIP(request)
    logininfor.loginLocation = await this.sharedService.getLocation(logininfor.ipaddr)
    logininfor.status = token ? '0' : '1'
    logininfor.msg = msg
    logininfor.loginTime = DateTime.now().toFormat("yyyy-MM-dd'T'HH:mm:ss")
    const browserVer = browser.version ? browser.version.split('.')[0] : ''
    logininfor.browser = (browser.name ?? '') + browserVer
    logininfor.os = (os.name ?? '') + (os.version ?? '')
    if (token) {
      // 如果登录成功，就记录这个登录信息，方便在线用户查询
      const user: SysUser = (request as any).user
      const deptName = user.dept ? user.dept.deptName : ''
      const onlineKey = sessionId
        ? AdminKeys.onlineSession(user.userId, sessionId)
        : AdminKeys.online(user.userId)
      const onlineData: AdminOnlineFields = {
        userName: logininfor.userName,
        ipaddr: logininfor.ipaddr,
        loginLocation: logininfor.loginLocation,
        browser: logininfor.browser,
        os: logininfor.os,
        status: logininfor.status,
        msg: logininfor.msg,
        loginTime: logininfor.loginTime,
        tokenId: onlineKey,
        deptName,
        sessionId,
        jwtToken,
      }
      await this.redis.set(onlineKey, JSON.stringify(onlineData), 'EX', SysRedisKeyTTL.ADMIN_ONLINE)
    }
    return await this.logininforRepository.save(logininfor)
  }

  /* 分页查询登录日志 */
  async logininforList(reqLogininforDto: ReqMonLogininforDto): Promise<PaginatedDto<MonLogininfor>> {
    const where: FindOptionsWhere<MonLogininfor> = {}
    if (reqLogininforDto.ipaddr) {
      where.ipaddr = Like(`%${reqLogininforDto.ipaddr}%`)
    }
    if (reqLogininforDto.userName) {
      where.userName = Like(`%${reqLogininforDto.userName}%`)
    }
    if (reqLogininforDto.status) {
      where.status = reqLogininforDto.status
    }
    if (reqLogininforDto.params) {
      const range = bizDateRangeWhere(reqLogininforDto.params.beginTime, reqLogininforDto.params.endTime)
      if (range) where.loginTime = range
    }
    const queryBuilder = this.logininforRepository.createQueryBuilder('logininfor').where(where)
    const loginSortExpr = reqLogininforDto.orderByColumn ? LOGININFOR_SORT_COLUMNS.get(reqLogininforDto.orderByColumn) : undefined
    if (loginSortExpr) {
      // 后端排序（严格列白名单映射 + 方向白名单，非法列名忽略回退默认排序）
      const order: 'ASC' | 'DESC' = reqLogininforDto.isAsc === 'descending' ? 'DESC' : 'ASC'
      queryBuilder.orderBy(loginSortExpr, order)
      if (loginSortExpr !== 'logininfor.loginTime') {
        queryBuilder.addOrderBy('logininfor.loginTime', 'DESC')
      }
      if (loginSortExpr !== 'logininfor.infoId') {
        queryBuilder.addOrderBy('logininfor.infoId', loginSortExpr === 'logininfor.loginTime' ? order : 'DESC')
      }
    } else {
      queryBuilder.addOrderBy('logininfor.loginTime', 'DESC').addOrderBy('logininfor.infoId', 'DESC')
    }
    const result = await queryBuilder
      .skip(reqLogininforDto.skip)
      .take(reqLogininforDto.take)
      .getManyAndCount()
    return {
      rows: result[0],
      total: result[1],
    }
  }

  /* 清除操作日志 */
  async deleteLogininfor(logininforArr: string[] | number[]) {
    return this.logininforRepository.delete(logininforArr)
  }

  /* 清空登录日志 */
  async cleanLogininfor() {
    return this.logininforRepository.createQueryBuilder('logininfor').delete().execute()
  }
}
