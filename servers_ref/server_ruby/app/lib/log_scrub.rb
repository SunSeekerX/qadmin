# 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入 API 访问/错误日志
# 逐字对齐 NestJS common/log_scrub.ts scrubSensitiveData，命中即整值替换
module LogScrub
  module_function

  # 命中即认为敏感：密码/密钥/令牌/盐/凭据等
  SENSITIVE_FIELD_PATTERN = /pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization/i
  MASK = '***'.freeze

  # 递归克隆并打码，命中 denylist 的字段整值替换为掩码；返回新对象，不改原始数据
  def scrub(data)
    case data
    when Hash
      data.each_with_object({}) do |(k, v), acc|
        acc[k] = SENSITIVE_FIELD_PATTERN.match?(k.to_s) ? MASK : scrub(v)
      end
    when Array
      data.map { |item| scrub(item) }
    else
      data
    end
  end
end
