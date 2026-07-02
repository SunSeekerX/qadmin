require 'fileutils'

# 文件存储抽象（可插拔），逐字对齐 NestJS shared/file_storage.ts createStorage/joinPosix/buildUrl
# local：本地磁盘（默认，init.sql 主配置即 local）；s3/ftp/sftp：远程后端
# 本端 Gemfile 未引入 aws-sdk/net-sftp/net-ftp，远程后端仅占位报错（见 README knownGaps）
# URL/路径拼接必须与 NestJS 完全一致：多端写同一桶/目录时 URL 相同
module FileStorage
  module_function

  # 按存储类型创建策略实例（s3/ftp/sftp，其余含 local/unknown 落 LocalStorage）
  def create(storage, config)
    case storage
    when 's3' then S3Storage.new(config)
    when 'ftp' then FtpStorage.new(config)
    when 'sftp' then SftpStorage.new(config)
    else LocalStorage.new(config)
    end
  end

  # 本地磁盘存储。WSL 多端共享卷：mkdir/chmod 0777 让各后端都能读写
  class LocalStorage
    def initialize(config)
      bp = config['basePath'].to_s
      @base_path = bp.empty? ? Env.upload_path : bp
      @domain = config['domain'].to_s
    end

    # 写入磁盘，返回 domain + '/' + storagePath（反斜杠转 '/'）
    def upload(storage_path, content, _mime)
      full = join_local(@base_path, storage_path)
      dir = File.dirname(full)
      unless Dir.exist?(dir)
        FileUtils.mkdir_p(dir)
        FileUtils.chmod(0o777, dir)
      end
      File.binwrite(full, content)
      FileUtils.chmod(0o777, full)
      "#{@domain}/#{storage_path}".tr('\\', '/')
    end

    # 删除：失败吞掉打印堆栈（文件已不在也算正常），对齐 NestJS catch(console.error)
    def delete(storage_path)
      full = join_local(@base_path, storage_path)
      File.delete(full) if File.file?(full)
    rescue StandardError => e
      warn e.full_message
    end

    def get_content(storage_path)
      full = join_local(@base_path, storage_path)
      raise ApiException.new('文件不存在') unless File.file?(full)

      File.binread(full)
    end

    private

    # path.join(basePath, storagePath) 等价：basePath 空时直接 storagePath
    def join_local(base_path, storage_path)
      return storage_path if base_path.empty?

      "#{base_path.sub(%r{[/\\]+\z}, '')}/#{storage_path.sub(%r{\A[/\\]+}, '')}"
    end
  end

  # S3 兼容存储占位：本端未引入 aws-sdk，落库配置可保存但上传/下载报错（见 knownGaps）
  class S3Storage
    def initialize(_config) = nil
    def upload(*) = raise(ApiException.new('server_ruby 暂未实现 S3 存储后端，请使用 local'))
    def delete(*) = raise(ApiException.new('server_ruby 暂未实现 S3 存储后端，请使用 local'))
    def get_content(*) = raise(ApiException.new('server_ruby 暂未实现 S3 存储后端，请使用 local'))
  end

  # FTP 存储占位：本端未引入 net-ftp gem（见 knownGaps）
  class FtpStorage
    def initialize(_config) = nil
    def upload(*) = raise(ApiException.new('server_ruby 暂未实现 FTP 存储后端，请使用 local'))
    def delete(*) = raise(ApiException.new('server_ruby 暂未实现 FTP 存储后端，请使用 local'))
    def get_content(*) = raise(ApiException.new('server_ruby 暂未实现 FTP 存储后端，请使用 local'))
  end

  # SFTP 存储占位：本端未引入 net-sftp gem（见 knownGaps）
  class SftpStorage
    def initialize(_config) = nil
    def upload(*) = raise(ApiException.new('server_ruby 暂未实现 SFTP 存储后端，请使用 local'))
    def delete(*) = raise(ApiException.new('server_ruby 暂未实现 SFTP 存储后端，请使用 local'))
    def get_content(*) = raise(ApiException.new('server_ruby 暂未实现 SFTP 存储后端，请使用 local'))
  end
end
