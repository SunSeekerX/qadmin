import { Controller, Get, Post, Query } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'

import { RequiresPermissions, RequiresRoles } from 'src/common/decorators'
import { MonDiagnosticsService } from './mon_diagnostics.service'
import { MonDiagProfileBusService } from './mon_diag_profile_bus.service'

// 性能诊断管理端（JWT + admin 角色）：后台 UI 用。
// AI 走 /monitor/diag/*（独立 diag key 认证），两套通道并存互不影响
@ApiTags('系统性能诊断(管理端)')
@Controller()
@RequiresPermissions('monitor:diagnostics:list')
export class MonDiagnosticsController {
  constructor(
    private readonly diagnosticsService: MonDiagnosticsService,
    private readonly profileBus: MonDiagProfileBusService,
  ) {}

  @Get('monitor/diagnostics/cpu-profile')
  @RequiresRoles('admin')
  @ApiOperation({ summary: 'CPU 采样分析（V8 profiler，阻塞 seconds 秒后返回）；worker 指定采样目标进程' })
  async runCpuProfile(@Query('seconds') seconds?: string, @Query('top') top?: string, @Query('format') format?: string, @Query('worker') worker?: string) {
    const sec = Math.min(60, Math.max(1, parseInt(seconds ?? '') || 10))
    const topN = Math.min(200, Math.max(1, parseInt(top ?? '') || 30))
    return await this.profileBus.dispatch(worker, sec, topN, format === 'raw')
  }

  @Get('monitor/diagnostics/workers')
  @RequiresRoles('admin')
  @ApiOperation({ summary: '在线 worker 列表（供采样选择目标进程）' })
  async listWorkers() {
    return await this.profileBus.listWorkers()
  }

  @Get('monitor/diagnostics/realtime')
  @RequiresRoles('admin')
  @ApiOperation({ summary: '实时运行指标（1 秒窗口实测 CPU%/ELU）' })
  async getRealtimeStats() {
    return await this.diagnosticsService.getRealtimeStats()
  }

  @Get('monitor/diagnostics/report')
  @RequiresRoles('admin')
  @ApiOperation({ summary: 'AI 综合诊断报告（与 /monitor/diag/report 同款）' })
  async getReport() {
    return await this.diagnosticsService.getAiReport()
  }

  @Get('monitor/diagnostics/diag-key')
  @RequiresRoles('admin')
  @ApiOperation({ summary: '获取 AI 诊断 Key（密钥敏感，锁定超管）' })
  async getDiagKey() {
    return { key: await this.diagnosticsService.getDiagKey() }
  }

  @Post('monitor/diagnostics/diag-key/regenerate')
  @RequiresRoles('admin')
  @ApiOperation({ summary: '生成/重置 AI 诊断 Key（密钥敏感，锁定超管）' })
  async regenerateDiagKey() {
    return { key: await this.diagnosticsService.regenerateDiagKey() }
  }
}
