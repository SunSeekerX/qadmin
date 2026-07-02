import { Controller, Get, Query, Headers } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'
import { Throttle } from '@nestjs/throttler'

import { Public } from 'src/common/decorators'
import { MonDiagnosticsService } from './mon_diagnostics.service'

// AI 诊断接口：持 diag key 免登录访问。Key 走请求头 X-Diag-Key（不进 URL，避免泄露到浏览器历史/代理日志/Referer）。
// 公开通道默认关闭（env MON_DIAG_PUBLIC_ENABLED=true 才开），未开时所有端点 404；已开但 Key 无效/未配置时 401。
@ApiTags('系统性能诊断(AI)')
@Controller()
export class MonDiagController {
  constructor(private readonly diagnosticsService: MonDiagnosticsService) {}

  @Get('monitor/diag/index')
  @Public()
  @Throttle({ default: { limit: 30, ttl: 60_000 } })
  @ApiOperation({ summary: '自描述入口：列出全部诊断端点' })
  async index(@Headers('x-diag-key') key: string) {
    await this.diagnosticsService.assertDiagKey(key)
    return {
      service: 'qadmin 系统性能诊断接口（NestJS worker 进程内视角）',
      usage: '所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，把入口 URL 末段 index 替换成该 path 即为完整地址，勿自行猜测 /api 等前缀（前缀随部署而变）。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker',
      endpoints: [
        { path: 'report', desc: '综合诊断报告(JSON)：实时 CPU%/ELU、进程指标(内存/事件循环/连接池/MySQL服务端/Redis/GC)、MySQL/Redis 慢查询。排查问题先看这个' },
        { path: 'cpu-profile?seconds=10&top=30', desc: 'CPU 采样(V8 profiler，阻塞 seconds 秒后返回)：函数级自身耗时占比+源码位置，可直接对照源码。seconds 1-60；加 &format=raw 返回原始 .cpuprofile 可导入 Chrome DevTools' },
        { path: 'realtime', desc: '1 秒窗口实测：真实 CPU%、事件循环利用率(ELU)、内存。ELU>0.9 说明主线程被同步代码占满' },
      ],
    }
  }

  @Get('monitor/diag/report')
  @Public()
  @Throttle({ default: { limit: 10, ttl: 60_000 } })
  @ApiOperation({ summary: 'AI 综合诊断报告' })
  async report(@Headers('x-diag-key') key: string) {
    await this.diagnosticsService.assertDiagKey(key)
    return await this.diagnosticsService.getAiReport()
  }

  @Get('monitor/diag/cpu-profile')
  @Public()
  @Throttle({ default: { limit: 6, ttl: 60_000 } })
  @ApiOperation({ summary: 'CPU 采样分析' })
  async cpuProfile(@Headers('x-diag-key') key: string, @Query('seconds') seconds?: string, @Query('top') top?: string, @Query('format') format?: string) {
    await this.diagnosticsService.assertDiagKey(key)
    const sec = Math.min(60, Math.max(1, parseInt(seconds ?? '') || 10))
    const topN = Math.min(200, Math.max(1, parseInt(top ?? '') || 30))
    return await this.diagnosticsService.runCpuProfile(sec, topN, format === 'raw')
  }

  @Get('monitor/diag/realtime')
  @Public()
  @Throttle({ default: { limit: 30, ttl: 60_000 } })
  @ApiOperation({ summary: '实时运行指标(1 秒窗口实测)' })
  async realtime(@Headers('x-diag-key') key: string) {
    await this.diagnosticsService.assertDiagKey(key)
    return await this.diagnosticsService.getRealtimeStats()
  }
}
