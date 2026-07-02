# 代码生成服务：从 DB schema 导入表元数据 → 配置 → 生成 CRUD 代码 → 批量导出 ZIP
# 逐行对齐 NestJS GenService(gen.service.ts) / PHP GenService。information_schema 走原始 SQL，无 ORM 关系
class GenService
  class << self
    def conn = ActiveRecord::Base.connection

    def db_name = Env.db_database

    # 已导入的生成表分页：tableName/tableComment 模糊，ORDER BY table_id DESC
    def list(table_name: nil, table_comment: nil, offset: 0, limit: 0)
      q = GenTable.all
      q = q.where('table_name LIKE ?', "%#{table_name}%") if table_name && !table_name.empty?
      q = q.where('table_comment LIKE ?', "%#{table_comment}%") if table_comment && !table_comment.empty?
      total = q.count
      q = q.order(table_id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| table_row(r) }, total]
    end

    # 数据库中尚未导入的表（读 information_schema，手动分页；take 缺省回退 10）
    def list_db_tables(table_name: nil, table_comment: nil, offset: 0, limit: 0)
      sql = +'SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime ' \
            'FROM information_schema.tables ' \
            "WHERE table_schema = ? AND table_name NOT IN ('gen_table', 'gen_table_column') " \
            'AND table_name NOT IN (SELECT table_name FROM gen_table)'
      binds = [db_name]
      if table_name && !table_name.empty?
        sql << ' AND table_name LIKE ?'
        binds << "%#{table_name}%"
      end
      if table_comment && !table_comment.empty?
        sql << ' AND table_comment LIKE ?'
        binds << "%#{table_comment}%"
      end
      sql << ' ORDER BY create_time DESC'
      all = exec(sql, binds)
      take = limit.positive? ? limit : 10
      slice = all[offset, take] || []
      rows = slice.map { |r| { 'tableName' => r['tableName'], 'tableComment' => r['tableComment'], 'createTime' => r['createTime'] } }
      [rows, all.length]
    end

    # 表 + 字段详情（columns 按 sort ASC）
    def get_info(table_id)
      row = GenTable.where(table_id: table_id.to_i).first
      raise ApiException.new('生成配置不存在') if row.nil?

      table = table_row(row)
      table['columns'] = find_columns(table_id.to_i)
      table
    end

    # 导入表（从 DB 读结构，建 gen_table + gen_table_column）
    def import_tables(table_names)
      now = Time.now.utc
      table_names.each do |table_name|
        next if GenTable.where(table_name: table_name).exists?

        meta = exec(
          'SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = ? AND table_name = ?',
          [db_name, table_name]
        )
        table_comment = meta[0] && meta[0]['tableComment'].to_s != '' ? meta[0]['tableComment'] : ''
        business_name = GenUtils.to_camel_case(GenUtils.strip_table_prefix(table_name))
        table = GenTable.new(
          table_name: table_name, table_comment: table_comment,
          class_name: GenUtils.to_pascal_case(GenUtils.strip_table_prefix(table_name)),
          business_name: business_name, module_name: 'system',
          function_name: table_comment.to_s.empty? ? business_name : table_comment,
          function_author: '', tpl_category: 'crud', package_name: '', gen_type: '0', gen_path: '/',
          tree_code: '', tree_parent_code: '', tree_name: '', sub_table_name: '', sub_table_fk_name: '',
          create_by: '', update_by: '', remark: '', create_time: now, update_time: now
        )
        table.save!
        cols = read_db_columns(table_name).each_with_index.map { |col, idx| build_column_row(table.table_id, col, idx + 1, now) }
        GenTableColumn.insert_all(cols) unless cols.empty?
      end
    end

    # 修改生成配置（表字段 + 各列配置）。表/列均白名单写入，缺省键不写
    def update(dto)
      dto = dto.transform_keys(&:to_s)
      table_id = dto['tableId'].to_i
      raise ApiException.new('生成配置不存在') unless GenTable.where(table_id: table_id).exists?

      now = Time.now.utc
      table_map = {
        'tableComment' => :table_comment, 'className' => :class_name, 'functionName' => :function_name,
        'functionAuthor' => :function_author, 'remark' => :remark, 'genType' => :gen_type,
        'genPath' => :gen_path, 'moduleName' => :module_name, 'businessName' => :business_name,
        'packageName' => :package_name, 'parentMenuId' => :parent_menu_id, 'tplCategory' => :tpl_category,
        'treeCode' => :tree_code, 'treeName' => :tree_name, 'treeParentCode' => :tree_parent_code,
        'subTableName' => :sub_table_name, 'subTableFkName' => :sub_table_fk_name
      }
      table_update = { update_time: now }
      table_map.each { |field, column| table_update[column] = dto[field] if dto.key?(field) }
      GenTable.where(table_id: table_id).update_all(table_update)

      columns = dto['columns'].is_a?(Array) ? dto['columns'] : []
      column_map = {
        'columnComment' => :column_comment, 'javaType' => :java_type, 'javaField' => :java_field,
        'isInsert' => :is_insert, 'isEdit' => :is_edit, 'isList' => :is_list, 'isQuery' => :is_query,
        'isRequired' => :is_required, 'queryType' => :query_type, 'htmlType' => :html_type,
        'dictType' => :dict_type, 'sort' => :sort
      }
      columns.each do |col|
        col = col.respond_to?(:to_h) ? col.to_h.transform_keys(&:to_s) : col
        next unless col.is_a?(Hash)

        column_id = col['columnId']
        next unless column_id && column_id.to_i.positive?

        col_update = { update_time: now }
        column_map.each { |field, column| col_update[column] = col[field] if col.key?(field) }
        GenTableColumn.where(column_id: column_id.to_i).update_all(col_update)
      end
    end

    # 删除生成配置（表 + 字段），程序级级联，两条 IN 删除
    def delete(table_ids)
      ids = table_ids.map(&:to_i).select(&:positive?)
      return if ids.empty?

      GenTable.where(table_id: ids).delete_all
      GenTableColumn.where(table_id: ids).delete_all
    end

    # 预览：返回 { 相对路径 => 源码 }
    def preview(table_id)
      table = get_info(table_id)
      GenTemplates.render_all(table, table['columns'] || [])
    end

    # 生成到磁盘：gen_type=1 写 genPath（限沙箱内），否则写 codegen-output/<业务名>
    def gen_code(table_name)
      row = GenTable.where(table_name: table_name).first
      raise ApiException.new('未导入该表，请先导入') if row.nil?

      table = table_row(row)
      table['columns'] = find_columns(row.table_id)
      files = GenTemplates.render_all(table, table['columns'])
      out_dir = resolve_out_dir(table)
      files.each do |rel, content|
        full = File.join(out_dir, rel)
        FileUtils.mkdir_p(File.dirname(full))
        File.write(full, content)
      end
      FileUtils.chmod_R(0o777, out_dir)
      { 'path' => out_dir }
    end

    # 批量生成：多表代码打包成 zip 二进制串供下载
    def batch_gen_code(table_names)
      raise ApiException.new('未选择要生成的表') if table_names.empty?

      tables = GenTable.where(table_name: table_names).to_a
      raise ApiException.new('未导入所选表，请先导入') if tables.empty?

      files = {}
      tables.each do |row|
        table = table_row(row)
        table['columns'] = find_columns(row.table_id)
        GenTemplates.render_all(table, table['columns']).each { |rel, content| files[rel] = content }
      end
      ZipWriter.build(files)
    end

    # 同步数据库：新增列补入，删除列移除，已有列配置保留
    def synch_db(table_name)
      row = GenTable.where(table_name: table_name).first
      raise ApiException.new('未导入该表') if row.nil?

      table_id = row.table_id
      db_cols = read_db_columns(table_name)
      existing = find_columns(table_id)
      existing_names = existing.map { |c| c['columnName'] }
      db_names = db_cols.map { |c| c['columnName'] }
      now = Time.now.utc
      to_add = []
      db_cols.reject { |c| existing_names.include?(c['columnName']) }.each_with_index do |col, idx|
        to_add << build_column_row(table_id, col, existing.length + idx + 1, now)
      end
      GenTableColumn.insert_all(to_add) unless to_add.empty?
      remove_ids = existing.reject { |c| db_names.include?(c['columnName']) }.map { |c| c['columnId'] }
      GenTableColumn.where(column_id: remove_ids).delete_all unless remove_ids.empty?
    end

    private

    # 执行只读原始 SQL（? 占位 + binds），返回 Array<Hash(string keys)>
    def exec(sql, binds)
      RawSql.query(sql, binds)
    end

    # 读取某表的列结构（information_schema）
    def read_db_columns(table_name)
      exec(
        'SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, ' \
        'is_nullable AS isNullable, column_key AS columnKey, extra AS extra ' \
        'FROM information_schema.columns WHERE table_schema = ? AND table_name = ? ORDER BY ordinal_position',
        [db_name, table_name]
      )
    end

    # gen_table_column 行（按 sort ASC，camelCase）
    def find_columns(table_id)
      GenTableColumn.where(table_id: table_id).order(sort: :asc).map { |r| column_row(r) }
    end

    # DB 列 → gen_table_column 插入行（含默认勾选/类型推断），对齐 NestJS buildColumn
    def build_column_row(table_id, db_col, sort, now)
      column_type = db_col['columnType'].to_s
      column_name = db_col['columnName'].to_s
      java_type = GenUtils.mysql_to_java_type(column_type)
      is_pk = db_col['columnKey'] == 'PRI' ? '1' : '0'
      is_base = GenUtils.base_column?(column_name)
      {
        table_id: table_id, column_name: column_name, column_comment: db_col['columnComment'].to_s,
        column_type: column_type, java_type: java_type, java_field: GenUtils.to_camel_case(column_name),
        is_pk: is_pk, is_increment: db_col['extra'].to_s.include?('auto_increment') ? '1' : '0',
        is_required: db_col['isNullable'] == 'NO' && is_pk != '1' && !is_base ? '1' : '0',
        is_insert: is_pk == '1' ? '0' : '1', is_edit: is_pk == '1' || is_base ? '0' : '1',
        is_list: is_base ? '0' : '1', is_query: '0', query_type: 'EQ',
        html_type: GenUtils.infer_html_type(column_name, java_type, GenUtils.text_type?(column_type)),
        dict_type: '', sort: sort, create_by: '', update_by: '', remark: '',
        create_time: now, update_time: now
      }
    end

    # 生成输出沙箱限定：gen_type=1 的 genPath 作为沙箱内子路径解析，禁止绝对路径/.. 逃逸
    def resolve_out_dir(table)
      sandbox_root = File.expand_path('codegen-output', Dir.pwd)
      sub = if table['genType'] == '1' && table['genPath'].to_s != '' && table['genPath'] != '/'
              table['genPath'].to_s.sub(%r{\A[/\\]+}, '')
            else
              table['businessName'].to_s.empty? ? 'gen' : table['businessName']
            end
      out_dir = File.expand_path(sub, sandbox_root)
      unless out_dir == sandbox_root || out_dir.start_with?("#{sandbox_root}#{File::SEPARATOR}")
        raise ApiException.new('生成路径越界，必须位于 codegen-output 沙箱目录内')
      end

      out_dir
    end

    def table_row(r)
      {
        'tableId' => r.table_id, 'tableName' => r.table_name, 'tableComment' => r.table_comment,
        'className' => r.class_name, 'tplCategory' => r.tpl_category, 'packageName' => r.package_name,
        'moduleName' => r.module_name, 'businessName' => r.business_name, 'functionName' => r.function_name,
        'functionAuthor' => r.function_author, 'genType' => r.gen_type, 'genPath' => r.gen_path,
        'parentMenuId' => r.parent_menu_id, 'treeCode' => r.tree_code, 'treeParentCode' => r.tree_parent_code,
        'treeName' => r.tree_name, 'subTableName' => r.sub_table_name, 'subTableFkName' => r.sub_table_fk_name,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def column_row(r)
      {
        'columnId' => r.column_id, 'tableId' => r.table_id, 'columnName' => r.column_name,
        'columnComment' => r.column_comment, 'columnType' => r.column_type, 'javaType' => r.java_type,
        'javaField' => r.java_field, 'isPk' => r.is_pk, 'isIncrement' => r.is_increment,
        'isRequired' => r.is_required, 'isInsert' => r.is_insert, 'isEdit' => r.is_edit,
        'isList' => r.is_list, 'isQuery' => r.is_query, 'queryType' => r.query_type,
        'htmlType' => r.html_type, 'dictType' => r.dict_type, 'sort' => r.sort,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end
  end
end
