require 'net/http'
require 'uri'

# 统一对外 HTTP 封装：禁止裸 Net::HTTP，所有外部请求经此记录（label + 方法 + URL + 状态/耗时）
# 对齐 NestJS src/common/http_logger.ts loggedFetch 的「统一记录」语义
# 返回 Net::HTTPResponse；网络层异常向上抛由调用方捕获并打印堆栈
module HttpClient
  module_function

  # method: :get/:post；headers: Hash；body: String（POST）
  def request(url, method: :get, headers: {}, body: nil, label: 'HTTP')
    uri = URI.parse(url)
    started = Time.now
    http = Net::HTTP.new(uri.host, uri.port)
    http.use_ssl = uri.scheme == 'https'

    req = build_request(uri, method, headers, body)
    res = http.request(req)
    elapsed = ((Time.now - started) * 1000).round
    warn "[#{label}] #{method.to_s.upcase} #{uri} -> #{res.code} (#{elapsed}ms)" if Env.dev?
    res
  rescue StandardError => e
    warn e.full_message
    raise
  end

  def build_request(uri, method, headers, body)
    path = uri.query ? "#{uri.path}?#{uri.query}" : uri.path
    req =
      case method
      when :post then Net::HTTP::Post.new(path)
      else Net::HTTP::Get.new(path)
      end
    headers.each { |k, v| req[k] = v }
    req.body = body if body
    req
  end
end
