require 'json'

# 字典管理服务（类型 + 数据 CRUD + 字典数据缓存读穿透）
# 逐字对齐 NestJS DictService。无前缀表，无 ORM 关系，无租户隔离
# 字典数据缓存物理 key qadmin:sys:dict:{dictType}（JSON 数组），与 NestJS 共享运行态
# 注：add/update 不失效缓存（对齐 NestJS），仅 refreshCache 清；缓存 TTL 自然过期兜底
class DictService
  class << self
    def redis = RedisConn.conn

    # ========== 字典类型 ==========

    # 新增或编辑字典类型（dictType 重复抛错；update 排除自身）
    def add_or_update_type(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      dict_id = attrs['dictId']
      is_update = dict_id && dict_id.to_i.positive?
      dup = find_by_dict_type(attrs['dictType'], is_update ? dict_id : nil)
      raise ApiException.new('该字典类型已存在，请更换') if dup

      now = Time.now.utc
      row = { dict_name: attrs['dictName'], dict_type: attrs['dictType'], status: attrs['status'], remark: attrs['remark'] }.reject { |_, v| v.nil? }
      if is_update
        row[:update_by] = user_name
        row[:update_time] = now
        SysDictType.where(dict_id: dict_id).update_all(row)
      else
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
        SysDictType.new(row).save!
      end
    end

    # 字典类型分页：dictName/dictType 模糊、status 精确、params 时间范围（右闭含 end）
    def type_list(dict_name: nil, dict_type: nil, status: nil, begin_time: nil, end_time: nil, offset: 0, limit: 0)
      q = SysDictType.all
      q = q.where('dict_name LIKE ?', "%#{dict_name}%") if dict_name && !dict_name.empty?
      q = q.where('dict_type LIKE ?', "%#{dict_type}%") if dict_type && !dict_type.empty?
      q = q.where(status: status) if status && !status.empty?
      q = q.where('create_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('create_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      q = q.order(create_time: :asc)
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |t| dict_type_row(t) }
      [rows, total]
    end

    # 按 dictType 查重，dict_id 存在则排除自身
    def find_by_dict_type(dict_type, dict_id = nil)
      q = SysDictType.where(dict_type: dict_type)
      q = q.where.not(dict_id: dict_id) if dict_id && dict_id.to_i.positive?
      q.first
    end

    # 删除字典类型：存在字典值则拒绝（对齐 NestJS 报错文案）
    def delete_by_dict_id_arr(dict_id_arr)
      ids = dict_id_arr.map(&:to_i)
      types = SysDictType.where(dict_id: ids).to_a
      error_ids = types.select { |t| SysDictData.where(dict_type_dict_id: t.dict_id).count.positive? }.map(&:dict_id)
      raise ApiException.new("字典编号为#{error_ids.join('、')}的字典存在字典值，请先删除字典值") unless error_ids.empty?

      SysDictType.where(dict_id: ids).delete_all
    end

    def find_dict_type_by_id(dict_id)
      row = SysDictType.where(dict_id: dict_id).first
      row ? dict_type_row(row) : nil
    end

    # ========== 字典数据 ==========

    # 通过 dictType 获取字典数据（排除停用，按 dictSort）并写入缓存
    def get_dict_data_by_dict_type(dict_type)
      cached = redis.get(RedisKeys.sys_dict(dict_type))
      return JSON.parse(cached) if cached

      rows = SysDictData
             .select('sys_dict_data.*')
             .joins("INNER JOIN sys_dict_type ON sys_dict_type.dict_id = sys_dict_data.dict_type_dict_id AND sys_dict_type.status = '0' AND sys_dict_type.dict_type = #{SysDictData.connection.quote(dict_type)}")
             .where("sys_dict_data.status = '0'")
             .order('sys_dict_data.dict_sort ASC')
             .map { |d| dict_data_row(d) }
      redis.set(RedisKeys.sys_dict(dict_type), rows.to_json, ex: RedisKeys::TTL_DICT_CACHE)
      rows
    end

    # 清除字典缓存：SCAN match qadmin:sys:dict:* 后 DEL（禁用 KEYS）
    def refresh_cache
      cursor = '0'
      loop do
        cursor, keys = redis.scan(cursor, match: RedisKeys::SYS_DICT_PATTERN, count: 100)
        redis.del(*keys) unless keys.empty?
        break if cursor == '0'
      end
    end

    # 字典数据分页：dictType 精确（join）、status 精确、dictLabel 模糊
    def dict_data_list(dict_type:, status: nil, dict_label: nil, offset: 0, limit: 0)
      q = SysDictData
          .select('sys_dict_data.*')
          .joins("INNER JOIN sys_dict_type ON sys_dict_type.dict_id = sys_dict_data.dict_type_dict_id AND sys_dict_type.dict_type = #{SysDictData.connection.quote(dict_type)}")
      q = q.where("sys_dict_data.status = ?", status) if status && !status.empty?
      q = q.where('sys_dict_data.dict_label LIKE ?', "%#{dict_label}%") if dict_label && !dict_label.empty?
      q = q.order('sys_dict_data.dict_sort ASC, sys_dict_data.create_time ASC')
      total = q.count(:all)
      q = q.offset(offset).limit(limit) if limit.positive?
      rows = q.map { |d| dict_data_row(d) }
      [rows, total]
    end

    # 新增或编辑字典数据（键值重复抛错；字典类型不存在抛错）
    def add_or_update_dict_data(attrs, user_name)
      attrs = attrs.transform_keys(&:to_s)
      dict_code = attrs['dictCode']
      is_update = dict_code && dict_code.to_i.positive?
      dup = get_dict_data_by_type_or_value(attrs['dictType'], attrs['dictValue'], is_update ? dict_code : nil)
      raise ApiException.new('该数据键值已存在，请更换') if dup

      dict_type = find_by_dict_type(attrs['dictType'])
      raise ApiException.new('字典类型不存在') if dict_type.nil?

      now = Time.now.utc
      row = build_dict_data_row(attrs)
      row[:dict_type_dict_id] = dict_type.dict_id
      if is_update
        row[:update_by] = user_name
        row[:update_time] = now
        SysDictData.where(dict_data: dict_code).update_all(row)
      else
        row[:create_by] = row[:update_by] = user_name
        row[:create_time] = row[:update_time] = now
        SysDictData.new(row).save!
      end
    end

    # 通过 dictCode 获取字典数据（附 dictType 字符串）
    def find_dict_data_by_id(dict_code)
      d = SysDictData
          .select('sys_dict_data.*, sys_dict_type.dict_type AS joined_dict_type')
          .joins('INNER JOIN sys_dict_type ON sys_dict_type.dict_id = sys_dict_data.dict_type_dict_id')
          .where('sys_dict_data.dict_data = ?', dict_code)
          .first
      return nil if d.nil?

      dict_data_row(d).merge('dictType' => d.joined_dict_type)
    end

    # 删除字典数据：DELETE WHERE dict_data IN (...)
    def delete_dict_data_by_ids(dict_code_arr)
      ids = dict_code_arr.map(&:to_i)
      SysDictData.where(dict_data: ids).delete_all unless ids.empty?
    end

    # 通过字典类型 + 键值查重，dictCode 存在则排除自身
    def get_dict_data_by_type_or_value(dict_type, dict_value, dict_code = nil)
      q = SysDictData
          .joins("INNER JOIN sys_dict_type ON sys_dict_type.dict_id = sys_dict_data.dict_type_dict_id AND sys_dict_type.dict_type = #{SysDictData.connection.quote(dict_type)}")
          .where('sys_dict_data.dict_value = ?', dict_value)
      q = q.where.not('sys_dict_data.dict_data = ?', dict_code) if dict_code && dict_code.to_i.positive?
      q.first
    end

    private

    def dict_type_row(t)
      {
        'dictId' => t.dict_id, 'dictName' => t.dict_name, 'dictType' => t.dict_type, 'status' => t.status,
        'createTime' => t.create_time, 'updateTime' => t.update_time,
        'createBy' => t.create_by, 'updateBy' => t.update_by, 'remark' => t.remark
      }
    end

    def dict_data_row(d)
      {
        'dictCode' => d.dict_data, 'dictSort' => d.dict_sort, 'dictLabel' => d.dict_label, 'dictValue' => d.dict_value,
        'cssClass' => d.css_class, 'listClass' => d.list_class, 'isDefault' => d.is_default, 'status' => d.status,
        'dictTypeId' => d.dict_type_dict_id, 'createTime' => d.create_time, 'updateTime' => d.update_time,
        'createBy' => d.create_by, 'updateBy' => d.update_by, 'remark' => d.remark
      }
    end

    def build_dict_data_row(attrs)
      {
        dict_sort: attrs['dictSort'], dict_label: attrs['dictLabel'], dict_value: attrs['dictValue'],
        css_class: attrs['cssClass'], list_class: attrs['listClass'], is_default: attrs['isDefault'],
        status: attrs['status'], remark: attrs['remark']
      }.reject { |_, v| v.nil? }
    end
  end
end
