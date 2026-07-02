# 请求参数校验：对齐 NestJS class-validator + 全局 ValidationPipe 语义
# 校验失败抛 BizError('VALIDATION_FAILED') → HTTP 400 + {code:400,msg,errCode:'VALIDATION_FAILED'}
#
# 用法（controller action 内）：
#   Validator.check(params, lang: req_lang) do |v|
#     v.required(:configKey);  v.string(:configKey)
#     v.int(:size, min: 1, max: 1000)
#   end
#
# 语义要点（与 class-validator 对齐）：
# - required：字段缺失(nil)即失败；空串对 @IsNotEmpty 字段失败，对仅 @IsString 字段不失败
# - 未标 optional 的类型校验：字段存在才校验类型（缺失由 required 管），对齐"无 @IsOptional 即必填 + 有类型器"
# - number/int：接受数字或可转数字的字符串（对齐 @Type(()=>Number)），'abc' 这种非数字失败
# - int：额外要求整数（浮点如 10.5 失败），对齐 @IsInt
# - array：必须为数组，字符串/标量失败（对齐 @IsArray）
class Validator
  # 校验失败：立即抛出（fail-fast，报第一个错，msg 具体到字段）
  class Fail < StandardError; end

  def self.check(params, lang: I18nCatalog::DEFAULT_LANG)
    v = new(params)
    yield v
  rescue Fail => e
    raise BizError.call('VALIDATION_FAILED', lang: lang)
  end

  def initialize(params)
    @p = params
  end

  # 顶层 body 必须是对象（JSON 数组/标量 body 拒绝，对齐 ValidationPipe 期望对象 DTO）
  # Rails 把 JSON 数组 body 包成 { _json: [...] }，标量则无对应键
  def object_body!
    fail! if @p.key?(:_json)
  end

  # 存在（非 nil）；allow_blank=false 时空串也失败（对齐 @IsNotEmpty）
  def required(key, allow_blank: true)
    val = @p[key]
    fail! if val.nil?
    fail! if !allow_blank && val.to_s.strip.empty?
  end

  # 字符串（存在才校验；Rails 参数标量都转 string，这里主要挡数组/对象）
  def string(key)
    return if @p[key].nil?
    fail! if @p[key].is_a?(Array) || @p[key].is_a?(Hash)
  end

  # 数字（接受数字或数字字符串，对齐 @Type(()=>Number) @IsNumber）
  def number(key, min: nil, max: nil)
    return if @p[key].nil?
    n = to_num(@p[key])
    fail! if n.nil?
    fail! if min && n < min
    fail! if max && n > max
  end

  # 整数（额外要求整数，浮点失败，对齐 @IsInt）
  def int(key, min: nil, max: nil)
    return if @p[key].nil?
    n = to_num(@p[key])
    fail! if n.nil? || n != n.to_i
    fail! if min && n < min
    fail! if max && n > max
  end

  # 数组（对齐 @IsArray）
  def array(key)
    return if @p[key].nil?
    fail! unless @p[key].is_a?(Array)
  end

  # 长度区间（对齐 @Length(min,max)）；仅字符串
  def length(key, min: nil, max: nil)
    return if @p[key].nil?
    len = @p[key].to_s.length
    fail! if min && len < min
    fail! if max && len > max
  end

  # 枚举取值（对齐 @IsIn）
  def in_set(key, allowed)
    return if @p[key].nil?
    fail! unless allowed.include?(@p[key])
  end

  # 正则匹配（对齐 @Matches）
  def matches(key, regex)
    return if @p[key].nil?
    fail! unless @p[key].to_s.match?(regex)
  end

  # URL（对齐 @IsUrl / validator.js isURL：默认允许无协议裸域名，但要求有合法 host；
  # 拒绝 javascript:/data: 等危险伪协议和空串）
  def url(key)
    return if @p[key].nil?
    s = @p[key].to_s.strip
    fail! if s.empty?
    # 有协议时只允许 http/https；无协议按裸域名处理
    if s =~ %r{\A([a-z][a-z0-9+.\-]*):}i
      fail! unless s.match?(%r{\Ahttps?://}i)
    end
    host = s.sub(%r{\Ahttps?://}i, '').split(%r{[/?#]}).first.to_s
    fail! unless host.match?(/\A[^\s]+\.[^\s]+\z/) # 需含点的 host，禁空白
  end

  private

  def fail!
    raise Fail
  end

  # 字符串/数字 → 数字，非法返回 nil（拒绝 'abc'，接受 '10'/'10.5'/10）
  def to_num(val)
    return val if val.is_a?(Numeric)
    s = val.to_s.strip
    return nil if s.empty?
    Float(s)
  rescue ArgumentError, TypeError
    nil
  end
end
