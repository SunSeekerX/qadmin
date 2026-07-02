require 'json'

# 压测 SSE 实时进度流（公开 + ticket 鉴权，无需 JWT）。对齐 NestJS @Public() GET proxy/stress-test/stream/:taskId
# 单独控制器：用 ActionController::Live 流式写 response.stream，且不继承 ApplicationController 的 authenticate!/日志 around_action
# 任何 worker 都能 serve：从 Redis 读 task 元数据 + 订阅 progress channel（进度由运行任务的 worker 经 Pub/Sub 广播过来）
class ProxyStreamController < ActionController::API
  include ActionController::Live

  # GET proxy/stress-test/stream/:taskId?ticket=
  def stress_test_stream
    response.headers['Content-Type'] = 'text/event-stream'
    response.headers['Cache-Control'] = 'no-cache'
    response.headers['X-Accel-Buffering'] = 'no'

    # 404/403 在 stream 打开前直接 JSON 渲染（render_json 回调），其余走 SSE 帧
    rendered = false
    render_json = lambda do |status, body|
      rendered = true
      response.status = status
      response.headers['Content-Type'] = 'application/json'
      response.stream.write(JSON.generate(body))
    end

    ProxyStressService.stream_sse(params[:taskId].to_s, params[:ticket].to_s, response.stream, render_json)
  rescue StandardError => e
    warn e.full_message
  ensure
    response.stream.close
  end
end
