# 抛业务异常：biz_code = 语义码，msg 按请求语言渲染
# 对齐 NestJS bizError / PHP BizErrors::bizError
module BizError
  module_function

  def call(code, lang: I18nCatalog::DEFAULT_LANG, args: nil)
    key, status = I18nCatalog::BIZ_ERRORS[code]
    raise ArgumentError, "未注册的业务错误码: #{code}" if key.nil?

    msg = I18nCatalog.t(key, lang: lang, args: args)
    ApiException.new(msg, status, code)
  end
end
