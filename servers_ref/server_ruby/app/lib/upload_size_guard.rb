# 上传体积边界守卫（Rack 中间件）：在 Rails 解析 multipart 之前，于框架边界层按「实际读取字节数」硬卡上限。
# 解决 guard_upload_size! 只看 Content-Length 的绕过问题——分块上传(Transfer-Encoding: chunked)无 Content-Length，
# content_length.to_i 退化成 0 守卫失效。本中间件包裹 rack.input，按真实读取累积字节超限即拒(413)，与 Content-Length 无关。
# 对齐 NestJS multer per-file 流式中断 / cpp Drogon setClientMaxBodySize 的「边界层拒绝」语义。
#
# 按路径前缀给各上传端点其真实上限（单文件 20MB / 多文件 common/uploads 20×20MB），multipart 头/boundary 留 1MB 余量。
class UploadSizeGuard
  # 读流超限异常（被 call 捕获转 413；也可能在 Rails 解析期被读流抛出，由 Rails 边界处理）
  class BodyTooLarge < StandardError; end

  # 包裹 rack.input：每次 read/gets/each 累计字节，超 max 抛 BodyTooLarge（解析期即中断，不缓冲整包）
  class LimitedInput
    def initialize(io, max)
      @io = io
      @max = max
      @read = 0
    end

    def read(length = nil, outbuf = nil)
      chunk = @io.read(length, outbuf)
      track(chunk&.bytesize || 0)
      chunk
    end

    def gets(*args)
      line = @io.gets(*args)
      track(line&.bytesize || 0)
      line
    end

    def each(&block)
      @io.each do |chunk|
        track(chunk.bytesize)
        block.call(chunk)
      end
    end

    def rewind = @io.rewind
    def close = (@io.close if @io.respond_to?(:close))

    # Rack 3 multipart 解析器会调用 rack.input 上 read/gets/each 之外的方法（size/set_encoding 等），
    # 未实现会让解析静默失败、请求挂死。其余方法一律委托底层 IO，只在读取三方法上累计字节
    def respond_to_missing?(name, include_private = false) = @io.respond_to?(name, include_private) || super

    def method_missing(name, *args, &block)
      @io.respond_to?(name) ? @io.public_send(name, *args, &block) : super
    end

    private

    def track(n)
      @read += n
      raise BodyTooLarge if @read > @max
    end
  end

  # 单文件上传 20MB；多文件 common/uploads 20×20MB；各放宽 1MB multipart 开销余量
  MARGIN = 1024 * 1024
  SINGLE_MAX = 20 * 1024 * 1024
  MULTI_MAX = SINGLE_MAX * 20

  def initialize(app)
    @app = app
  end

  def call(env)
    max = limit_for(env)
    return @app.call(env) unless max

    # 1. 有 Content-Length 且超限：直接拒，省去读流
    declared = env['CONTENT_LENGTH'].to_i
    return too_large if declared > max + MARGIN

    # 2. 无/不可信 Content-Length（分块上传）：包裹 rack.input，按实际读取字节硬卡
    env['rack.input'] = LimitedInput.new(env['rack.input'], max + MARGIN) if env['rack.input']
    @app.call(env)
  rescue BodyTooLarge
    too_large
  end

  private

  # 仅对已知上传端点限流；返回该端点上限，非上传端点返回 nil（不干预）
  def limit_for(env)
    return nil unless env['REQUEST_METHOD'] == 'POST'

    path = env['PATH_INFO'].to_s
    return MULTI_MAX if path.end_with?('/common/uploads')
    return SINGLE_MAX if path.end_with?('/common/upload', '/infra/file/upload', '/system/user/profile/avatar')

    nil
  end

  def too_large
    body = '{"code":500,"msg":"上传文件超过大小限制（20MB）"}'
    [200, { 'content-type' => 'application/json; charset=utf-8' }, [body]]
  end
end
