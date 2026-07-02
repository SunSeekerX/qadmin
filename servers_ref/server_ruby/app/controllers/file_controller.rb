# 文件管理控制器（薄壳）。端点/权限串逐字对齐 NestJS FileController
# 上传白名单 + 20MB 限制对齐 NestJS uploadFileFilter/UPLOAD_MAX_FILE_SIZE，挡 .html/.svg/.js 防 XSS
class FileController < ApplicationController
  before_action :authenticate!

  # 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行（同源静态托管下可被利用做 XSS/钓鱼）
  UPLOAD_ALLOWED_EXTS = %w[
    jpg jpeg png gif webp bmp ico
    pdf doc docx xls xlsx ppt pptx csv txt zip
  ].freeze
  UPLOAD_MAX_FILE_SIZE = 20 * 1024 * 1024

  # POST infra/file/upload —— 上传文件
  def upload
    require_permissions!('infra:file:add')
    guard_upload_size!
    record = FileService.upload(read_upload(params[:file]))
    render_data(record)
  end

  # GET infra/file/download/:id —— 下载文件
  def download
    require_permissions!('infra:file:query')
    record, content = FileService.get_content(params[:id])
    send_data content,
              type: record.type.to_s.empty? ? 'application/octet-stream' : record.type,
              filename: record.name,
              disposition: 'attachment'
  end

  # ========== 存储配置（路由须在通用 :ids 前声明，见 routes.rb）==========

  # GET infra/file/config/list —— 分页查询存储配置
  def config_list
    require_permissions!('infra:file-config:query')
    offset, limit = pagination
    rows, total = FileService.config_list(name: params[:name], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # POST infra/file/config —— 新增存储配置
  def add_config
    require_permissions!('infra:file-config:add')
    validate! do |v|
      v.object_body!
      v.required(:name); v.string(:name)
      v.required(:storage); v.string(:storage); v.in_set(:storage, %w[local s3 ftp sftp])
    end
    FileService.add_config(config_params)
    render_ok
  end

  # PUT infra/file/config —— 编辑存储配置
  def update_config
    require_permissions!('infra:file-config:edit')
    FileService.update_config(config_params)
    render_ok
  end

  # PUT infra/file/config/:id/master —— 设为主配置
  def set_master
    require_permissions!('infra:file-config:edit')
    FileService.set_master(params[:id])
    render_ok
  end

  # DELETE infra/file/config/:ids —— 删除存储配置（逗号分隔）
  def delete_config
    require_permissions!('infra:file-config:remove')
    FileService.delete_config(params[:ids].to_s.split(','))
    render_ok
  end

  # ========== 文件 ==========

  # GET infra/file/list —— 分页查询文件
  def list
    require_permissions!('infra:file:query')
    offset, limit = pagination
    rows, total = FileService.file_list(name: params[:name], offset: offset, limit: limit)
    render_page(rows, total)
  end

  # DELETE infra/file/:ids —— 删除文件（逗号分隔）
  def destroy
    require_permissions!('infra:file:remove')
    FileService.delete_file(params[:ids].to_s.split(','))
    render_ok
  end

  private

  # 校验上传文件（白名单 + 大小），读出 {name,content,mime,size}
  def read_upload(uploaded)
    raise ApiException.new('未接收到上传文件') if uploaded.nil? || !uploaded.respond_to?(:original_filename)

    name = uploaded.original_filename.to_s
    dot = name.rindex('.')
    ext = dot.nil? || dot.zero? ? '' : name[(dot + 1)..].downcase
    unless UPLOAD_ALLOWED_EXTS.include?(ext)
      raise ApiException.new("不支持的上传文件类型: #{ext.empty? ? '无扩展名' : ".#{ext}"}")
    end

    # 先按 tempfile 大小卡（uploaded.size 不读进内存），通过后再 read 内容
    raise ApiException.new('上传文件超过大小限制（20MB）') if uploaded.size > UPLOAD_MAX_FILE_SIZE
    content = uploaded.read

    { name: name, content: content, mime: uploaded.content_type.to_s, size: content.bytesize }
  end

  def config_params
    params.permit(:id, :name, :storage, :master, config: {}).to_h
  end
end
