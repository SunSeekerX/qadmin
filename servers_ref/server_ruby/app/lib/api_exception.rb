# 业务异常，复刻 NestJS ApiException(msg, errCode, bizCode) 的 httpStatus/errCode 语义
# - ApiException.new('x')        -> http 200, body code 500
# - ApiException.new('x', 401)   -> http 200, body code 401（会话/权限一律 401）
# - ApiException.new('x', 500)   -> http 200, body code 500
# - ApiException.new('x', 400/403) -> http=code, body code=code
# biz_code = 对外语义码（语言无关，序列化到信封 errCode 字段），仅 BizError.call 抛出时带
class ApiException < StandardError
  attr_reader :err_code, :http_status, :biz_code

  def initialize(msg, err_code = nil, biz_code = nil)
    super(msg)
    if err_code == 401
      @http_status = 200
      @err_code = 401
    elsif err_code == 500
      @http_status = 200
      @err_code = 500
    else
      @http_status = err_code || 200
      @err_code = err_code || 500
    end
    @biz_code = biz_code
  end
end
