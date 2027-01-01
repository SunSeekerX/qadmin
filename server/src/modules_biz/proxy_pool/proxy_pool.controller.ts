import { Controller, Get, Post, Put, Delete, Body, Param, Query, Res, ParseIntPipe, BadRequestException } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'
import { Response } from 'express'

import { RequiresPermissions, Public } from 'src/common/decorators'
import { ProxyPoolService } from './proxy_pool.service'
import { ProxyHealthService } from './proxy_health.service'
import { ProxyStatsChService } from './proxy_stats_ch.service'
import { TlsFingerprintService } from './tls_fingerprint.service'
import { ProxyStressService, StressTestRequest } from './proxy_stress.service'
import * as dtos from './proxy.dto'

@ApiTags('代理池管理')
@Controller('proxy')
export class ProxyPoolController {
  constructor(
    private proxyPoolService: ProxyPoolService,
    private proxyHealthService: ProxyHealthService,
    private proxyStatsChService: ProxyStatsChService,
    private tlsFingerprintService: TlsFingerprintService,
    private proxyStressService: ProxyStressService,
  ) {}

  @ApiOperation({ summary: '页面初始化数据（代理+分组+关联+健康检查配置）' })
  @Get('init')
  async init() {
    const base = await this.proxyPoolService.getInitBase()
    return { ...base, healthCheckConfig: this.proxyHealthService.getConfig() }
  }

  @ApiOperation({ summary: '获取路由表状态（调试）' })
  @Get('route-stats')
  async getRouteStats() {
    return this.proxyPoolService.getRouteStats()
  }

  @ApiOperation({ summary: '获取代理列表' })
  @Get('list')
  async list(@Query() query: dtos.QueryProxyDto) {
    const { list, total } = await this.proxyPoolService.findAll(query)
    return { rows: list, total }
  }

  @ApiOperation({ summary: '批量删除代理' })
  @Delete('batch/:ids')
  @RequiresPermissions('biz:proxy:remove')
  async deleteMany(@Param('ids') ids: string) {
    const idArr = ids.split(',').map(Number)
    await this.proxyPoolService.deleteMany(idArr)
    return { message: `已删除 ${idArr.length} 个代理` }
  }

  @ApiOperation({ summary: '触发全部代理健康检查' })
  @Post('health-check/all')
  @RequiresPermissions('biz:proxy:edit')
  async healthCheckAll() {
    const started = await this.proxyHealthService.tryManualCheckAll()
    return { started, message: started ? '健康检查完成' : '已有健康检查在进行中，请稍后重试' }
  }

  // ========== 压测（固定路径，必须在 :id 前面） ==========

  @ApiOperation({ summary: '启动压测任务' })
  @Post('stress-test')
  @RequiresPermissions('biz:proxy:edit')
  async stressTestStart(@Body() body: StressTestRequest) {
    if (!body.proxyId || body.proxyId <= 0) throw new BadRequestException('proxyId 必填')
    return await this.proxyStressService.startTask(body)
  }

  @ApiOperation({ summary: '压测 SSE 实时进度（ticket 认证，无需 JWT）' })
  @Public()
  @Get('stress-test/stream/:taskId')
  async stressTestStream(@Param('taskId') taskId: string, @Query('ticket') ticket: string, @Res() res: Response) {
    await this.proxyStressService.streamSSE(taskId, ticket, res)
  }

  @ApiOperation({ summary: '停止压测任务' })
  @Post('stress-test/stop/:taskId')
  @RequiresPermissions('biz:proxy:edit')
  async stressTestStop(@Param('taskId') taskId: string) {
    const err = await this.proxyStressService.stopTask(taskId)
    if (err) throw new BadRequestException(err)
    return { message: '已停止' }
  }

  @ApiOperation({ summary: '获取压测任务列表' })
  @Get('stress-test/tasks')
  async stressTestTasks() {
    return await this.proxyStressService.listTasks()
  }

  @ApiOperation({ summary: '获取预设压测目标' })
  @Get('stress-test/targets')
  async stressTestTargets() {
    return this.proxyStressService.getPresetTargets()
  }

  // ========== 配置管理（固定路径，必须在 :id 前面） ==========

  @ApiOperation({ summary: '获取健康检查配置' })
  @Get('config/health-check')
  async getHealthCheckConfig() {
    return this.proxyHealthService.getConfig()
  }

  @ApiOperation({ summary: '更新健康检查配置' })
  @Put('config/health-check')
  @RequiresPermissions('biz:proxy:edit')
  async updateHealthCheckConfig(@Body() dto: dtos.UpdateHealthCheckConfigDto) {
    const config = await this.proxyHealthService.updateConfig(dto)
    return config
  }

  @ApiOperation({ summary: '获取传输层配置（全局默认）' })
  @Get('config/transport')
  async getTransportConfig() {
    return this.proxyPoolService.getTransportConfig()
  }

  @ApiOperation({ summary: '更新传输层配置（全局默认）' })
  @Put('config/transport')
  @RequiresPermissions('biz:proxy:edit')
  async updateTransportConfig(@Body() dto: dtos.UpdateTransportConfigDto) {
    return this.proxyPoolService.updateTransportConfig(dto)
  }

  // ========== 分组管理（固定路径，必须在 :id 前面） ==========

  @ApiOperation({ summary: '获取分组列表' })
  @Get('group/list')
  async listGroups() {
    const list = await this.proxyPoolService.findAllGroups()
    return { rows: list }
  }

  @ApiOperation({ summary: '创建分组' })
  @Post('group')
  @RequiresPermissions('biz:proxy:add')
  async createGroup(@Body() dto: dtos.CreateProxyGroupDto) {
    const group = await this.proxyPoolService.createGroup(dto)
    return { id: group.id, message: '创建成功' }
  }

  @ApiOperation({ summary: '更新分组' })
  @Put('group/:id')
  @RequiresPermissions('biz:proxy:edit')
  async updateGroup(@Param('id', ParseIntPipe) id: number, @Body() dto: dtos.UpdateProxyGroupDto) {
    await this.proxyPoolService.updateGroup(id, dto)
    return { message: '更新成功' }
  }

  @ApiOperation({ summary: '删除分组' })
  @Delete('group/:id')
  @RequiresPermissions('biz:proxy:remove')
  async deleteGroup(@Param('id', ParseIntPipe) id: number) {
    await this.proxyPoolService.deleteGroup(id)
    return { message: '删除成功' }
  }

  @ApiOperation({ summary: '批量获取代理的分组' })
  @Post('groups/batch')
  async getProxiesGroups(@Body() dto: { proxyIds: number[] }) {
    const map = await this.proxyPoolService.getProxiesGroupIds(dto.proxyIds)
    const result: Record<number, number[]> = {}
    for (const [k, v] of map) result[k] = v
    return result
  }

  // ========== ClickHouse 统计（固定路径，必须在 :id 前面） ==========

  @ApiOperation({ summary: '统计仪表盘（综合数据）' })
  @Get('stats/dashboard')
  async getDashboard(@Query() dto: dtos.ProxyStatsDashboardDto) {
    return this.proxyStatsChService.queryDashboard(dto.timeRange || '1h')
  }

  @ApiOperation({ summary: '切换日志' })
  @Get('stats/switch-logs')
  async getSwitchLogs(@Query() dto: dtos.ProxySwitchLogQueryDto) {
    return this.proxyStatsChService.querySwitchLogs({ proxyId: dto.proxyId, switchSource: dto.switchSource, contextKey: dto.contextKey, limit: dto.pageSize || 50, offset: ((dto.pageNum || 1) - 1) * (dto.pageSize || 50) })
  }

  // ========== TLS 指纹配置（固定路径，必须在 :id 前面） ==========

  @ApiOperation({ summary: 'TLS 指纹配置列表' })
  @Get('tls-profiles/list')
  async listTlsProfiles() {
    const list = await this.tlsFingerprintService.findAll()
    return { rows: list }
  }

  @ApiOperation({ summary: 'TLS 指纹配置详情' })
  @Get('tls-profiles/:id')
  async getTlsProfile(@Param('id', ParseIntPipe) id: number) {
    return await this.tlsFingerprintService.findById(id)
  }

  @ApiOperation({ summary: '创建 TLS 指纹配置' })
  @Post('tls-profiles')
  @RequiresPermissions('biz:proxy:add')
  async createTlsProfile(@Body() dto: dtos.CreateTlsFingerprintProfileDto) {
    const profile = await this.tlsFingerprintService.create(dto)
    return { id: profile.id, message: '创建成功' }
  }

  @ApiOperation({ summary: '更新 TLS 指纹配置' })
  @Put('tls-profiles/:id')
  @RequiresPermissions('biz:proxy:edit')
  async updateTlsProfile(@Param('id', ParseIntPipe) id: number, @Body() dto: dtos.UpdateTlsFingerprintProfileDto) {
    await this.tlsFingerprintService.update(id, dto)
    return { message: '更新成功' }
  }

  @ApiOperation({ summary: '删除 TLS 指纹配置' })
  @Delete('tls-profiles/:id')
  @RequiresPermissions('biz:proxy:remove')
  async deleteTlsProfile(@Param('id', ParseIntPipe) id: number) {
    await this.tlsFingerprintService.remove(id)
    return { message: '删除成功' }
  }

  @ApiOperation({ summary: '测试 TLS 指纹配置' })
  @Post('tls-profiles/test')
  @RequiresPermissions('biz:proxy:edit')
  async testTlsProfile(@Body() dto: dtos.TestTlsFingerprintProfileDto) {
    return await this.tlsFingerprintService.testProfile(dto.host, dto.port ?? 443, dto.profileId)
  }

  @ApiOperation({ summary: '批量检查代理 URL（不需要先创建）' })
  @Post('batch-check')
  @RequiresPermissions('biz:proxy:edit')
  async batchCheckUrls(@Body() dto: { urls: string[] }) {
    if (!Array.isArray(dto.urls) || !dto.urls.length) {
      return { results: [], truncated: false, total: 0, checked: 0 }
    }
    const truncated = dto.urls.length > 100
    const urls = dto.urls.slice(0, 100)
    const results = await this.proxyHealthService.checkProxyUrls(urls)
    return { results, truncated, total: dto.urls.length, checked: urls.length }
  }

  // ========== :id 参数路由（必须放在所有固定路径之后） ==========

  @ApiOperation({ summary: '获取代理详情' })
  @Get(':id')
  async getById(@Param('id', ParseIntPipe) id: number) {
    return await this.proxyPoolService.findById(id)
  }

  @ApiOperation({ summary: '获取代理的 per-context 统计' })
  @Get(':id/context-stats')
  async getContextStats(@Param('id', ParseIntPipe) id: number) {
    return this.proxyPoolService.getProxyContextStats(id)
  }

  @ApiOperation({ summary: '创建代理' })
  @Post()
  @RequiresPermissions('biz:proxy:add')
  async create(@Body() dto: dtos.CreateProxyDto) {
    const proxy = await this.proxyPoolService.create(dto)
    return { id: proxy.id, message: '创建成功' }
  }

  @ApiOperation({ summary: '批量创建代理' })
  @Post('batch')
  @RequiresPermissions('biz:proxy:add')
  async createMany(@Body() dto: { items: Array<{ name: string; url: string }> }) {
    const result = await this.proxyPoolService.createMany(dto.items)
    const msg = result.failed ? `已创建 ${result.created} 个，失败 ${result.failed} 个` : `已创建 ${result.created} 个代理`
    return { message: msg, ...result }
  }

  @ApiOperation({ summary: '更新代理' })
  @Put(':id')
  @RequiresPermissions('biz:proxy:edit')
  async update(@Param('id', ParseIntPipe) id: number, @Body() dto: dtos.UpdateProxyDto) {
    await this.proxyPoolService.update(id, dto)
    return { message: '更新成功' }
  }

  @ApiOperation({ summary: '删除代理' })
  @Delete(':id')
  @RequiresPermissions('biz:proxy:remove')
  async delete(@Param('id', ParseIntPipe) id: number) {
    await this.proxyPoolService.delete(id)
    return { message: '删除成功' }
  }

  @ApiOperation({ summary: '健康检查单个代理' })
  @Post(':id/health-check')
  @RequiresPermissions('biz:proxy:edit')
  async healthCheck(@Param('id', ParseIntPipe) id: number) {
    const result = await this.proxyHealthService.checkProxyById(id)
    return result
  }

  @ApiOperation({ summary: '代理质量检测' })
  @Post(':id/quality-check')
  @RequiresPermissions('biz:proxy:edit')
  async qualityCheck(@Param('id', ParseIntPipe) id: number) {
    const result = await this.proxyHealthService.checkProxyQuality(id)
    return result
  }

  @ApiOperation({ summary: '获取代理健康检查历史' })
  @Get(':id/health-history')
  async getHealthHistory(@Param('id', ParseIntPipe) id: number) {
    return await this.proxyHealthService.getHealthHistory(id)
  }

  @ApiOperation({ summary: '清除代理健康检查历史' })
  @Delete(':id/health-history')
  @RequiresPermissions('biz:proxy:remove')
  async clearHealthHistory(@Param('id', ParseIntPipe) id: number) {
    await this.proxyHealthService.clearHealthHistory(id)
    return { message: '已清除' }
  }

  @ApiOperation({ summary: '获取代理的分组' })
  @Get(':id/groups')
  async getProxyGroups(@Param('id', ParseIntPipe) id: number) {
    const groupIds = await this.proxyPoolService.getProxyGroupIds(id)
    return { groupIds }
  }

  @ApiOperation({ summary: '设置代理的分组' })
  @Put(':id/groups')
  @RequiresPermissions('biz:proxy:edit')
  async setProxyGroups(@Param('id', ParseIntPipe) id: number, @Body() dto: { groupIds: number[] }) {
    await this.proxyPoolService.setProxyGroups(id, dto.groupIds)
    return { message: '设置成功' }
  }

  @ApiOperation({ summary: '单代理延迟趋势' })
  @Get(':id/latency-trend')
  async getLatencyTrend(@Param('id', ParseIntPipe) id: number, @Query() dto: dtos.ProxyStatsQueryDto) {
    return this.proxyStatsChService.queryLatencyTrend(id, dto.timeRange || '1h', dto.contextKey)
  }

  @ApiOperation({ summary: '单代理 ClickHouse 历史 Context 统计' })
  @Get(':id/context-history')
  async getContextHistory(@Param('id', ParseIntPipe) id: number, @Query() dto: dtos.ProxyStatsQueryDto) {
    return this.proxyStatsChService.queryContextHistory(id, dto.timeRange || '1h')
  }
}
