# 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串
# 产物面向本仓技术栈：Ruby/Rails 后端(model/service/controller/routes，照 system/post 形态) + Vue3/ElementPlus + 菜单 SQL
# table/columns 均为 Hash（camelCase 字符串键），与 GenService 取出的行一致
module GenTemplates
  module_function

  # 构造渲染上下文（对应 buildCtx）
  def build_ctx(table, columns)
    class_name = present(table['className']) || GenUtils.to_pascal_case(GenUtils.strip_table_prefix(table['tableName'].to_s))
    business_name = present(table['businessName']) || GenUtils.to_camel_case(GenUtils.strip_table_prefix(table['tableName'].to_s))
    module_name = present(table['moduleName']) || 'system'
    function_name = present(table['functionName']) || present(table['tableComment']) || class_name
    pk = columns.find { |c| c['isPk'] == '1' } || columns[0]
    {
      'table' => table, 'columns' => columns, 'className' => class_name,
      'entityVar' => class_name.empty? ? '' : class_name[0].downcase + class_name[1..],
      'businessName' => business_name, 'moduleName' => module_name, 'functionName' => function_name,
      'routePath' => "#{module_name}/#{business_name}", 'perm' => "#{module_name}:#{business_name}",
      'pk' => pk, 'pkField' => pk ? f(pk, 'javaField', 'id') : 'id'
    }
  end

  # 非空值或 nil
  def present(v) = v.nil? || v.to_s.empty? ? nil : v.to_s

  # 去单引号 + 换行（写入生成代码/SQL 前清洗）
  def safe(str) = str.to_s.tr("'", '').tr("\n", ' ')

  # 取列字段（缺省安全）
  def f(col, key, default = '') = (col[key].nil? ? default : col[key]).to_s

  # camelCase → snake_case（生成 Ruby model/列名用）
  def snake(str)
    str.to_s.gsub(/([A-Z])/) { "_#{Regexp.last_match(1).downcase}" }.sub(/\A_/, '')
  end

  # 业务列：剔除主键与基类列
  def biz_columns(columns)
    columns.reject { |c| c['isPk'] == '1' || GenUtils.base_column?(f(c, 'columnName')) }
  end

  # 查询列 / 列表列 / 表单列
  def query_columns(columns) = columns.select { |c| c['isQuery'] == '1' && c['isPk'] != '1' }
  def list_columns(columns) = columns.select { |c| c['isList'] == '1' && c['isPk'] != '1' }
  def form_columns(columns) = columns.select { |c| (c['isInsert'] == '1' || c['isEdit'] == '1') && c['isPk'] != '1' }

  # ========== Ruby model（ActiveRecord，无 association，照 sys_post 形态）==========
  def render_model(table, columns)
    ctx = build_ctx(table, columns)
    l = []
    l << "# #{ctx['functionName']}：对应表 #{table['tableName']}。无 association，无 ORM 关系"
    l << "class #{ctx['className']} < ApplicationRecord"
    l << "  self.table_name = '#{table['tableName']}'"
    l << "  self.primary_key = '#{snake(ctx['pkField'])}'"
    l << 'end'
    l << ''
    l.join("\n")
  end

  # ========== Ruby service（静态方法 + AR query builder，照 NoticeService 形态）==========
  def render_service(table, columns)
    ctx = build_ctx(table, columns)
    cls = ctx['className']
    pk_snake = snake(ctx['pkField'])
    q_cols = query_columns(columns)
    l = []
    l << "# #{ctx['functionName']}服务（CRUD）。无 ORM 关系，列关联程序拼"
    l << "class #{cls}Service"
    l << '  class << self'
    l << '    # 分页查询'
    l << '    def list(params = {}, offset: 0, limit: 0)'
    l << "      q = #{cls}.all"
    q_cols.each do |col|
      field = snake(f(col, 'javaField'))
      key = f(col, 'javaField')
      if f(col, 'queryType') == 'LIKE'
        l << "      q = q.where('#{field} LIKE ?', \"%\#{params['#{key}']}%\") if present?(params['#{key}'])"
      else
        l << "      q = q.where(#{field}: params['#{key}']) if present?(params['#{key}'])"
      end
    end
    l << '      total = q.count'
    l << "      q = q.order(#{pk_snake}: :desc)"
    l << '      q = q.offset(offset).limit(limit) if limit.positive?'
    l << '      [q.map { |r| row(r) }, total]'
    l << '    end'
    l << ''
    l << '    def find_by_id(id)'
    l << "      r = #{cls}.where(#{pk_snake}: id).first"
    l << '      r ? row(r) : nil'
    l << '    end'
    l << ''
    l << '    # 新增或编辑（带主键则编辑）'
    l << '    def add_or_update(attrs, user_name)'
    l << '      attrs = attrs.transform_keys(&:to_s)'
    l << "      id = attrs['#{ctx['pkField']}']"
    l << '      now = Time.now.utc'
    l << '      row_attrs = build_row(attrs)'
    l << '      if id && id.to_i.positive?'
    l << '        row_attrs[:update_by] = user_name'
    l << '        row_attrs[:update_time] = now'
    l << "        #{cls}.where(#{pk_snake}: id.to_i).update_all(row_attrs)"
    l << '      else'
    l << '        row_attrs[:create_by] = row_attrs[:update_by] = user_name'
    l << '        row_attrs[:create_time] = row_attrs[:update_time] = now'
    l << "        #{cls}.new(row_attrs).save!"
    l << '      end'
    l << '    end'
    l << ''
    l << '    # 批量删除'
    l << '    def delete(id_arr)'
    l << '      ids = id_arr.map(&:to_i).select(&:positive?)'
    l << "      #{cls}.where(#{pk_snake}: ids).delete_all unless ids.empty?"
    l << '    end'
    l << ''
    l << '    private'
    l << ''
    l << '    def present?(v) = !v.nil? && !v.to_s.empty?'
    l << ''
    l << '    # 写入列集（camelCase attrs → snake 列）'
    l << '    def build_row(attrs)'
    l << '      {'
    biz_columns(columns).each do |col|
      field = snake(f(col, 'javaField'))
      key = f(col, 'javaField')
      l << "        #{field}: attrs['#{key}'],"
    end
    l << '      }.reject { |_, v| v.nil? }'
    l << '    end'
    l << ''
    l << '    def row(r)'
    l << '      {'
    out = ["'#{ctx['pkField']}' => r.#{pk_snake}"]
    biz_columns(columns).each { |col| out << "'#{f(col, 'javaField')}' => r.#{snake(f(col, 'javaField'))}" }
    out << "'createTime' => r.create_time" << "'updateTime' => r.update_time"
    l << "        #{out.join(', ')}"
    l << '      }'
    l << '    end'
    l << '  end'
    l << 'end'
    l << ''
    l.join("\n")
  end

  # ========== Ruby controller（薄壳，照 NoticeController 形态）==========
  def render_controller(table, columns)
    ctx = build_ctx(table, columns)
    cls = ctx['className']
    svc = "#{cls}Service"
    perm = ctx['perm']
    fn = ctx['functionName']
    q_keys = query_columns(columns).map { |c| f(c, 'javaField') }
    permit_keys = ([ctx['pkField']] + form_columns(columns).map { |c| f(c, 'javaField') }).uniq
    l = []
    l << "# #{fn}控制器（薄壳）。权限串/端点对齐生成约定"
    l << "class #{cls}Controller < ApplicationController"
    l << '  before_action :authenticate!'
    l << ''
    l << '  # 分页查询'
    l << '  def list'
    l << "    require_permissions!('#{perm}:query')"
    l << '    offset, limit = pagination'
    qp = q_keys.map { |k| ":#{k}" }.join(', ')
    l << "    query = params.permit(#{qp}).to_h"
    l << "    rows, total = #{svc}.list(query, offset: offset, limit: limit)"
    l << '    render_page(rows, total)'
    l << '  end'
    l << ''
    l << '  # 详情'
    l << '  def show'
    l << "    require_permissions!('#{perm}:query')"
    l << "    render_data(#{svc}.find_by_id(params[:#{ctx['pkField']}]))"
    l << '  end'
    l << ''
    l << '  # 新增'
    l << '  def create'
    l << "    require_permissions!('#{perm}:add')"
    l << "    #{svc}.add_or_update(body_params, current_user_name)"
    l << '    render_ok'
    l << '  end'
    l << ''
    l << '  # 编辑'
    l << '  def update'
    l << "    require_permissions!('#{perm}:edit')"
    l << "    #{svc}.add_or_update(body_params, current_user_name)"
    l << '    render_ok'
    l << '  end'
    l << ''
    l << '  # 删除（逗号分隔）'
    l << '  def destroy'
    l << "    require_permissions!('#{perm}:remove')"
    l << "    #{svc}.delete(params[:ids].to_s.split(','))"
    l << '    render_ok'
    l << '  end'
    l << ''
    l << '  private'
    l << ''
    pp = permit_keys.map { |k| ":#{k}" }.join(', ')
    l << "  def body_params = params.permit(#{pp}).to_h"
    l << 'end'
    l << ''
    l.join("\n")
  end

  # ========== routes（Rails，照 config/routes.rb 形态，挂在全局前缀 scope 内）==========
  def render_routes(table, columns)
    ctx = build_ctx(table, columns)
    bn = ctx['businessName']
    mn = ctx['moduleName']
    base = "#{mn}/#{bn}"
    ctrl = snake(bn)
    l = []
    l << "# #{ctx['functionName']} 路由（粘贴进 config/routes.rb 全局前缀 scope 内）"
    l << "get    '#{base}/list',     to: '#{ctrl}#list'"
    l << "post   '#{base}',          to: '#{ctrl}#create'"
    l << "put    '#{base}',          to: '#{ctrl}#update'"
    l << "get    '#{base}/:#{ctx['pkField']}', to: '#{ctrl}#show'"
    l << "delete '#{base}/:ids',      to: '#{ctrl}#destroy'"
    l << ''
    l.join("\n")
  end

  # ========== 前端 api（就地 http_api.js）==========
  def render_api(table, columns)
    ctx = build_ctx(table, columns)
    c = ctx['className']
    p = ctx['routePath']
    l = []
    l << "import request from '@/libs/request'"
    l << ''
    l << "// #{ctx['functionName']}"
    l << "export const list#{c} = (params) => request({ url: '/#{p}/list', method: 'GET', params })"
    l << "export const get#{c} = (id) => request({ url: `/#{p}/${id}`, method: 'GET' })"
    l << "export const add#{c} = (data) => request({ url: '/#{p}', method: 'POST', data })"
    l << "export const update#{c} = (data) => request({ url: '/#{p}', method: 'PUT', data })"
    l << "export const del#{c} = (ids) => request({ url: `/#{p}/${ids}`, method: 'DELETE' })"
    l << ''
    l.join("\n")
  end

  # ========== 前端 Vue 页面（Element Plus + script setup）==========
  def render_vue(table, columns)
    ctx = build_ctx(table, columns)
    c = ctx['className']
    perm = ctx['perm']
    fn = ctx['functionName']
    pk = ctx['pkField']
    q_cols = query_columns(columns)
    list_cols = list_columns(columns)
    form_cols = form_columns(columns)
    l = []
    l << '<template>'
    l << '  <div class="app-container">'
    l << '    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">'
    q_cols.each do |col|
      label = safe(f(col, 'columnComment'))
      field = f(col, 'javaField')
      l << "      <el-form-item label=\"#{label}\" prop=\"#{field}\">"
      l << "        <el-input v-model=\"queryParams.#{field}\" placeholder=\"请输入#{label}\" clearable @keyup.enter=\"handleQuery\" />"
      l << '      </el-form-item>'
    end
    l << '      <el-form-item>'
    l << '        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>'
    l << '        <el-button icon="Refresh" @click="resetQuery">重置</el-button>'
    l << '      </el-form-item>'
    l << '    </el-form>'
    l << '    <el-row :gutter="10" class="mb8">'
    l << "      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['#{perm}:add']\">新增</el-button></el-col>"
    l << "      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['#{perm}:remove']\">删除</el-button></el-col>"
    l << '    </el-row>'
    l << '    <el-table v-loading="loading" :data="list" @selection-change="handleSelectionChange">'
    l << '      <el-table-column type="selection" width="55" align="center" />'
    list_cols.each do |col|
      l << "      <el-table-column label=\"#{safe(f(col, 'columnComment'))}\" align=\"center\" prop=\"#{f(col, 'javaField')}\" />"
    end
    l << '      <el-table-column label="操作" align="center" width="160">'
    l << '        <template #default="scope">'
    l << "          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['#{perm}:edit']\">修改</el-button>"
    l << "          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['#{perm}:remove']\">删除</el-button>"
    l << '        </template>'
    l << '      </el-table-column>'
    l << '    </el-table>'
    l << '    <pagination v-show="total > 0" :total="total" v-model:page="queryParams.pageNum" v-model:limit="queryParams.pageSize" @pagination="getList" />'
    l << '    <el-dialog :title="title" v-model="open" width="500px" append-to-body>'
    l << '      <el-form ref="formRef" :model="form" :rules="rules" label-width="100px">'
    form_cols.each do |col|
      label = safe(f(col, 'columnComment'))
      field = f(col, 'javaField')
      l << "        <el-form-item label=\"#{label}\" prop=\"#{field}\">"
      if f(col, 'htmlType') == 'textarea'
        l << "          <el-input v-model=\"form.#{field}\" type=\"textarea\" placeholder=\"请输入#{label}\" />"
      else
        l << "          <el-input v-model=\"form.#{field}\" placeholder=\"请输入#{label}\" />"
      end
      l << '        </el-form-item>'
    end
    l << '      </el-form>'
    l << '      <template #footer>'
    l << '        <el-button type="primary" @click="submitForm">确 定</el-button>'
    l << '        <el-button @click="cancel">取 消</el-button>'
    l << '      </template>'
    l << '    </el-dialog>'
    l << '  </div>'
    l << '</template>'
    l << ''
    l << '<script setup>'
    l << "import { list#{c}, get#{c}, add#{c}, update#{c}, del#{c} } from './http_api'"
    l << ''
    l << 'const { proxy } = getCurrentInstance()'
    l << 'const list = ref([])'
    l << 'const open = ref(false)'
    l << 'const loading = ref(true)'
    l << 'const showSearch = ref(true)'
    l << 'const ids = ref([])'
    l << 'const total = ref(0)'
    l << "const title = ref('')"
    q_init = q_cols.map { |col| "#{f(col, 'javaField')}: undefined" }.join(', ')
    l << "const queryParams = ref({ pageNum: 1, pageSize: 10#{q_init.empty? ? '' : ", #{q_init}"} })"
    l << 'const form = ref({})'
    l << 'const formRef = ref()'
    l << 'const queryRef = ref()'
    l << 'const rules = {}'
    l << ''
    l << 'function getList() {'
    l << '  loading.value = true'
    l << "  list#{c}(queryParams.value).then((response) => {"
    l << '    list.value = response.data.rows'
    l << '    total.value = response.data.total'
    l << '    loading.value = false'
    l << '  })'
    l << '}'
    l << 'function handleQuery() { queryParams.value.pageNum = 1; getList() }'
    l << 'function resetQuery() { proxy.resetForm("queryRef"); handleQuery() }'
    l << "function handleSelectionChange(selection) { ids.value = selection.map((item) => item.#{pk}) }"
    l << 'function reset() { form.value = {}; proxy.resetForm("formRef") }'
    l << 'function cancel() { open.value = false; reset() }'
    l << "function handleAdd() { reset(); open.value = true; title.value = \"新增#{fn}\" }"
    l << 'function handleUpdate(row) {'
    l << '  reset()'
    l << "  get#{c}(row.#{pk}).then((response) => { form.value = response.data; open.value = true; title.value = \"修改#{fn}\" })"
    l << '}'
    l << 'function submitForm() {'
    l << '  formRef.value.validate((valid) => {'
    l << '    if (!valid) return'
    l << "    const action = form.value.#{pk} ? update#{c} : add#{c}"
    l << '    action(form.value).then(() => {'
    l << "      proxy.$modal.msgSuccess(form.value.#{pk} ? \"修改成功\" : \"新增成功\")"
    l << '      open.value = false'
    l << '      getList()'
    l << '    })'
    l << '  })'
    l << '}'
    l << 'function handleDelete(row) {'
    l << "  const delIds = row ? [row.#{pk}] : ids.value"
    l << "  proxy.$modal.confirm(\"确认删除选中的#{fn}？\").then(() => {"
    l << "    return del#{c}(delIds.join(\",\"))"
    l << '  }).then(() => { getList(); proxy.$modal.msgSuccess("删除成功") }).catch(() => {})'
    l << '}'
    l << ''
    l << 'getList()'
    l << '</script>'
    l << ''
    l.join("\n")
  end

  # ========== 菜单 SQL ==========
  def render_sql(table, columns)
    ctx = build_ctx(table, columns)
    parent = table['parentMenuId'] || 0
    fn = ctx['functionName']
    bn = ctx['businessName']
    mn = ctx['moduleName']
    perm = ctx['perm']
    l = []
    l << "-- #{fn} 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）"
    l << '-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面'
    l << 'INSERT INTO `sys_menu` (`menu_name`, `parent_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)'
    l << "VALUES ('#{fn}', #{parent}, 1, '#{bn}', '#{mn}/#{bn}/index', 'C', '#{perm}:list', '#');"
    l << '-- 按钮权限(F)：parent_id 改成上面新建菜单的 menu_id'
    l << '-- INSERT INTO `sys_menu` (`menu_name`,`parent_id`,`order_num`,`menu_type`,`perms`) VALUES'
    l << "--   ('#{fn}查询', @menuId, 1, 'F', '#{perm}:query'),"
    l << "--   ('#{fn}新增', @menuId, 2, 'F', '#{perm}:add'),"
    l << "--   ('#{fn}修改', @menuId, 3, 'F', '#{perm}:edit'),"
    l << "--   ('#{fn}删除', @menuId, 4, 'F', '#{perm}:remove');"
    l << ''
    l.join("\n")
  end

  # 生成全部产物：返回 { 相对路径 => 源码 }
  def render_all(table, columns)
    ctx = build_ctx(table, columns)
    base = "#{ctx['moduleName']}/#{ctx['businessName']}"
    cls = ctx['className']
    bn = ctx['businessName']
    {
      # 后端：对应 servers_ref/server_ruby/app/{models,services,controllers}
      "servers_ref/server_ruby/models/#{snake(bn)}.rb" => render_model(table, columns),
      "servers_ref/server_ruby/services/#{snake(bn)}_service.rb" => render_service(table, columns),
      "servers_ref/server_ruby/controllers/#{snake(bn)}_controller.rb" => render_controller(table, columns),
      "servers_ref/server_ruby/routes/#{bn}_routes.rb" => render_routes(table, columns),
      # 前端：对应 server_admin_ui/src/views/<module>/<business>/
      "ui/views/#{base}/index.vue" => render_vue(table, columns),
      "ui/views/#{base}/http_api.js" => render_api(table, columns),
      # 菜单 + 权限 SQL
      "sql/#{bn}_menu.sql" => render_sql(table, columns)
    }
  end
end
