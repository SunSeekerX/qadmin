require 'json'

# API 访问日志采集：把单次请求落库到 api_access_log（+5xx 时 api_error_log）
# 逐行对齐 NestJS ApiAccessLogInterceptor.record / PHP ApiLogCapture。由 ApplicationController 的
# around_action 在响应产出（或异常）后调用。全过程吞异常（采集绝不能影响请求本身）
# 异步写不阻塞热路径：写库放后台线程（各自 checkout AR 连接），吞错打堆栈忽略
class ApiLogCapture
  URL_MAX = 255
  UA_MAX = 512
  MSG_MAX = 512
  TEXT_MAX = 60_000

  class << self
    # 采集开关：API_ACCESS_LOG_ENABLE=false 关闭（默认开启）
    def enabled? = Env.api_access_log_enable?

    # 记录访问日志。err 非 nil 表示 action 抛了异常（已由 rescue_from 渲染为 status 响应）
    def record(request:, user_id:, duration_ms:, status:, result_code:, result_msg:, err:)
      params = build_params(request)
      now = Time.now.utc
      user_ip = req_ip(request)
      user_agent = cut(request.headers['User-Agent'].to_s, UA_MAX)
      request_url = cut(original_url(request), URL_MAX)

      access = {
        user_id: user_id.to_i, request_method: request.request_method, request_url: request_url,
        request_params: params, user_ip: cut(user_ip, 50), user_agent: user_agent,
        status: status, result_code: result_code, result_msg: cut(result_msg.to_s, MSG_MAX),
        duration: duration_ms, create_time: now
      }

      # 仅服务端异常（HTTP >=500）写错误日志；业务 ApiException（HTTP 200）属预期不记
      error = nil
      if err && status >= 500
        error = {
          user_id: user_id.to_i, request_method: request.request_method, request_url: request_url,
          request_params: params, user_ip: cut(user_ip, 50), user_agent: user_agent,
          exception_name: cut(err.class.name.to_s, URL_MAX), exception_message: cut(err.message.to_s, TEXT_MAX),
          exception_stack_trace: cut(err.full_message(highlight: false).to_s, TEXT_MAX),
          process_status: '0', create_time: now
        }
      end

      write_async(access, error)
    rescue StandardError => e
      # 采集自身异常绝不能冒泡到请求
      warn e.full_message
    end

    private

    # 后台写：从连接池独立 checkout AR 连接（mysql2 原生 client 非线程安全，线程长持连接会被
    # dev reaper/reload 回收成悬空指针 → C 层 segfault），吞错打堆栈（热路径不阻塞，对齐 NestJS .catch）
    def write_async(access, error)
      Thread.new do
        ActiveRecord::Base.connection_pool.with_connection do
          begin
            ApiLogService.add_access_log(access)
          rescue StandardError => e
            warn e.full_message
          end
          if error
            begin
              ApiLogService.add_error_log(error)
            rescue StandardError => e
              warn e.full_message
            end
          end
        end
      end
    end

    # requestParams = JSON({params, query, body}) 截断到 60000，写库前按字段名 denylist 脱敏
    def build_params(request)
      payload = LogScrub.scrub(
        'params' => request.path_parameters.except(:controller, :action),
        'query' => request.query_parameters,
        'body' => request.request_parameters
      )
      cut(payload.to_json, TEXT_MAX)
    end

    # 原始请求 URL（含 query string），对齐 NestJS originalUrl
    def original_url(request)
      qs = request.query_string
      qs.empty? ? request.path : "#{request.path}?#{qs}"
    end

    # 取请求 IP：XFF 优先，去 ::ffff: 前缀（与 ApplicationController#client_ip 同口径）
    def req_ip(request)
      xff = request.headers['X-Forwarded-For']
      ip = xff && !xff.to_s.empty? ? xff.to_s.split(',').first.to_s.strip : request.remote_ip
      ip.sub('::ffff:', '')
    end

    # 按字符截断（多字节安全）
    def cut(str, max)
      str.to_s[0, max].to_s
    end
  end
end
