require 'securerandom'

# 通用文件上传控制器（薄壳）：本地落盘到 Env.upload_path，按 日期/UUID 生成 key，返回 /upload 路径
# 对齐 NestJS UploadController('common') saveLocalUpload。用户态上传不进 file 管理表（决策见 NestJS）
# 上传白名单/大小限制复用 FileController 常量，挡 .html/.svg/.js 防 XSS
class CommonController < ApplicationController
  before_action :authenticate!

  # POST common/upload —— 单文件上传
  def upload
    guard_upload_size!
    file = read_upload(params[:file])
    render_data(save_local(file))
  end

  # POST common/uploads —— 多文件上传（最多 20 个）
  def uploads
    guard_upload_size!(FileController::UPLOAD_MAX_FILE_SIZE * 20)
    files = Array(params[:files]).first(20).map { |f| read_upload(f) }
    render_data(files.map { |f| save_local(f) })
  end

  private

  # 落盘到 upload_path，按 日期/UUID 生成 key，返回 {fileName,originalname,mimetype,size}
  def save_local(file)
    ext = File.extname(file[:name])
    if ext.empty? && !file[:mime].empty?
      subtype = file[:mime].split('/')[1].to_s.split('+').first
      ext = ".#{subtype}" unless subtype.to_s.empty?
    end
    storage_path = "#{Time.now.utc.strftime('%Y/%m/%d')}/#{SecureRandom.uuid}#{ext}"
    file_name = FileStorage::LocalStorage.new('basePath' => Env.upload_path, 'domain' => '/upload')
                                         .upload(storage_path, file[:content], file[:mime])
    { 'fileName' => file_name, 'originalname' => file[:name], 'mimetype' => file[:mime], 'size' => file[:size] }
  end

  # 校验上传文件（白名单 + 大小），读出 {name,content,mime,size}
  def read_upload(uploaded)
    raise ApiException.new('未接收到上传文件') if uploaded.nil? || !uploaded.respond_to?(:original_filename)

    name = uploaded.original_filename.to_s
    dot = name.rindex('.')
    ext = dot.nil? || dot.zero? ? '' : name[(dot + 1)..].downcase
    unless FileController::UPLOAD_ALLOWED_EXTS.include?(ext)
      raise ApiException.new("不支持的上传文件类型: #{ext.empty? ? '无扩展名' : ".#{ext}"}")
    end

    # 先按 tempfile 大小卡（uploaded.size 不读进内存），通过后再 read 内容
    raise ApiException.new('上传文件超过大小限制（20MB）') if uploaded.size > FileController::UPLOAD_MAX_FILE_SIZE
    content = uploaded.read

    { name: name, content: content, mime: uploaded.content_type.to_s, size: content.bytesize }
  end
end
