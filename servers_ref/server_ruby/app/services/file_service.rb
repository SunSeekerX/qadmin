require 'securerandom'

# 文件服务：上传/下载/列表/删除 + 存储配置 CRUD。逐行对齐 NestJS FileService
# 表名：file_config（存储配置）、file（文件记录，注意表名就是 file 不是 file_record）
# 无 ORM 关系，config_id 程序关联；密钥子键出参打码、更新打码值保持原值
class FileService
  # L1 缓存主配置（进程内），配置变更时清空。多 worker/多端共存时仅清自己进程缓存
  @master_cache = nil

  class << self
    # 取主配置：L1 -> DB（master='1'）；无主配置抛错
    def master_config
      @master_cache ||= InfraFileConfig.where(master: '1').first
      raise ApiException.new('未配置主文件存储，请先在文件配置中设置主配置') if @master_cache.nil?

      @master_cache
    end

    # 上传：走主配置，按 日期/UUID.ext 生成 key，落存储 + 记录，返回 {id,name,url,size}
    def upload(file)
      raise ApiException.new('未接收到上传文件') if file.nil?

      config = master_config
      storage = FileStorage.create(config.storage, decode_config(config.config))
      ext = extname(file[:name])
      storage_path = "#{Time.now.utc.strftime('%Y/%m/%d')}/#{SecureRandom.uuid}#{ext}"
      url = storage.upload(storage_path, file[:content], file[:mime])
      now = Time.now.utc
      record = InfraFile.new(
        config_id: config.id, name: file[:name], path: storage_path, url: url,
        type: file[:mime], size: file[:size], create_by: '', update_by: '',
        create_time: now, update_time: now
      )
      record.save!
      { 'id' => record.id, 'name' => record.name, 'url' => url, 'size' => record.size }
    end

    # 下载内容：按 id 取记录 -> 取其存储配置 -> 从存储后端按 path 读字节，返回 [record, content]
    def get_content(id)
      record = InfraFile.where(id: id.to_i).first
      raise ApiException.new('文件不存在') if record.nil?

      config = InfraFileConfig.where(id: record.config_id).first
      raise ApiException.new('文件存储配置不存在') if config.nil?

      storage = FileStorage.create(config.storage, decode_config(config.config))
      [record, storage.get_content(record.path)]
    end

    # 文件分页：name 模糊，ORDER BY id DESC
    def file_list(name: nil, offset: 0, limit: 0)
      q = InfraFile.all
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      total = q.count
      q = q.order(id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| file_row(r) }, total]
    end

    # 删除文件：先按各自配置删存储（best-effort），再一条 WHERE id IN 删记录
    def delete_file(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      return if ids.empty?

      records = InfraFile.where(id: ids).to_a
      config_ids = records.map(&:config_id).uniq
      config_map = InfraFileConfig.where(id: config_ids).index_by(&:id)
      records.each do |record|
        config = config_map[record.config_id]
        FileStorage.create(config.storage, decode_config(config.config)).delete(record.path) if config
      end
      InfraFile.where(id: ids).delete_all
    end

    # ========== 存储配置 ==========

    # 新增配置：master 缺省 '0'，config 存 JSON 字符串
    def add_config(attrs)
      attrs = attrs.transform_keys(&:to_s)
      now = Time.now.utc
      InfraFileConfig.new(
        name: attrs['name'], storage: attrs['storage'], config: encode_config(attrs['config']),
        master: attrs['master'] || '0', create_by: '', update_by: '', remark: '',
        create_time: now, update_time: now
      ).save!
      @master_cache = nil
    end

    # 编辑配置：存在性校验后更新；密钥子键留空/打码值保持原值不覆盖
    def update_config(attrs)
      attrs = attrs.transform_keys(&:to_s)
      exist = InfraFileConfig.where(id: attrs['id'].to_i).first
      raise ApiException.new('存储配置不存在') if exist.nil?

      config = merge_config_secrets(decode_config(attrs['config']), decode_config(exist.config))
      InfraFileConfig.where(id: attrs['id'].to_i).update_all(
        name: attrs['name'], storage: attrs['storage'], config: config.to_json,
        master: attrs['master'] || '0', update_time: Time.now.utc
      )
      @master_cache = nil
    end

    # 设为主配置：先把所有 master='1' 降级，再把目标升为 master='1'（两条独立 UPDATE，对齐 NestJS）
    def set_master(id)
      exist = InfraFileConfig.where(id: id.to_i).first
      raise ApiException.new('存储配置不存在') if exist.nil?

      now = Time.now.utc
      InfraFileConfig.where(master: '1').update_all(master: '0', update_time: now)
      InfraFileConfig.where(id: id.to_i).update_all(master: '1', update_time: now)
      @master_cache = nil
    end

    # 删除配置：一条 WHERE id IN（无存在性校验、无级联，orphans file 记录，对齐 NestJS）
    def delete_config(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      InfraFileConfig.where(id: ids).delete_all unless ids.empty?
      @master_cache = nil
    end

    # 配置分页：name 模糊，ORDER BY create_time ASC；出参打码密钥子键
    def config_list(name: nil, offset: 0, limit: 0)
      q = InfraFileConfig.all
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| config_row(r) }, total]
    end

    private

    def file_row(r)
      {
        'id' => r.id, 'configId' => r.config_id, 'name' => r.name, 'path' => r.path,
        'url' => r.url, 'type' => r.type, 'size' => r.size,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def config_row(r)
      {
        'id' => r.id, 'name' => r.name, 'storage' => r.storage,
        'config' => mask_config(decode_config(r.config)), 'master' => r.master,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    # config 内密钥子键出参打码（accessKey/secretKey/password），endpoint/bucket/host 等仍可见
    def mask_config(config)
      %w[accessKey secretKey password].each do |k|
        config[k] = '******' if config[k] && !config[k].to_s.empty?
      end
      config
    end

    # 更新时密钥子键若留空/打码值，保持原值不覆盖（对齐 NestJS mergeConfigSecrets/isMaskedOrEmpty）
    def merge_config_secrets(incoming, existing)
      %w[accessKey secretKey password].each do |k|
        incoming[k] = existing[k] if Sensitive.masked_or_empty?(incoming[k])
      end
      incoming
    end

    # config 列：DB json 列可能已是 Hash，也可能是字符串
    def decode_config(config)
      return config if config.is_a?(Hash)

      parsed = JSON.parse(config.to_s)
      parsed.is_a?(Hash) ? parsed : {}
    rescue JSON::ParserError
      {}
    end

    # 入参 config 规整为 JSON 字符串（DB json 列写字符串）
    def encode_config(config)
      decode_config(config).to_json
    end

    # 提取扩展名（含点），复刻 Node path.extname：basename 最后一个 '.' 起；无点或以点开头返回 ''
    def extname(name)
      base = File.basename(name.to_s)
      pos = base.rindex('.')
      pos.nil? || pos.zero? ? '' : base[pos..]
    end
  end
end
