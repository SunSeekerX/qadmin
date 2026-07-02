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
    if (reqOperLogDto.orderByColumn) {
      //后端排序
      const order = reqOperLogDto.isAsc === 'descending' ? 'DESC' : 'ASC'
      queryBuilder.orderBy(`operLog.${reqOperLogDto.orderByColumn}`, order)
    }
    const result = await queryBuilder
      .addOrderBy('operLog.operTime', 'DESC')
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
    logininfor.browser = browser.name + browser.version.split('.')[0]
    logininfor.os = os.name + os.version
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
    if (reqLogininforDto.orderByColumn) {
      //后端排序
      const order = reqLogininforDto.isAsc === 'descending' ? 'DESC' : 'ASC'
      queryBuilder.orderBy(`logininfor.${reqLogininforDto.orderByColumn}`, order)
    }
    const result = await queryBuilder.skip(reqLogininforDto.skip).take(reqLogininforDto.take).getManyAndCount()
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
