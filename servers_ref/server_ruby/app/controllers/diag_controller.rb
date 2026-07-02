# AI 诊断公开接口控制器（薄壳）。持 diag key 免登录访问，Key 走请求头 X-Diag-Key
# 端点逐字对齐 NestJS MonDiagController。公开通道默认关闭(MON_DIAG_PUBLIC_ENABLED)，未开时 404；Key 无效 401
# 无 JWT 守卫（不继承 authenticate!），由 assert_diag_key! 鉴权
class DiagController < ApplicationController
  # 自描述入口：列出全部诊断端点
  def index
    DiagnosticsService.assert_diag_key!(diag_key_header)
    prefix = Env.api_global_prefix.to_s
    render json: {
      service: 'qadmin 系统性能诊断接口（Ruby worker 进程内视角）',
      usage: '所有端点都在请求头带 X-Diag-Key:<诊断Key>。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker。Ruby 当前仅提供 report/realtime（不支持函数级 CPU 采样）',
      endpoints: [
        { path: "#{prefix}/monitor/diag/report", desc: '综合诊断报告(JSON)：实时 CPU、进程指标、Redis 慢查询。排查问题先看这个' },
        { path: "#{prefix}/monitor/diag/realtime", desc: '1 秒窗口实测：真实 CPU%、内存、运行时长。Ruby 当前 eventLoopUtilization 固定为 null' }
      ]
    }
  end

  # AI 综合诊断报告
  def report
    DiagnosticsService.assert_diag_key!(diag_key_header)
    render json: DiagnosticsService.get_ai_report
  end

  # 实时运行指标（1 秒窗口实测）
  def realtime
    DiagnosticsService.assert_diag_key!(diag_key_header)
    render json: DiagnosticsService.get_realtime_stats
  end

  private

  def diag_key_header = request.headers['X-Diag-Key']
end
