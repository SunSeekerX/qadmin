import Foundation

// 代码生成模板（纯函数）：GenTableVO + 列 → 各产物源码字符串。
// 产物面向本后端技术栈：Swift/Vapor(Models/Service/Controller/routes) + Vue3/ElementPlus + 菜单 SQL。
// 对齐 NestJS gen_templates.ts 的产物结构；后端模板用 Swift 风格（PHP 版同理产 PHP 模板）。
enum GenTemplates {
    struct Ctx {
        let table: GenTableVO
        let columns: [GenTableColumnVO]
        let className: String
        let entityVar: String
        let businessName: String
        let moduleName: String
        let functionName: String
        let routePath: String
        let perm: String
        let pk: GenTableColumnVO?
        let pkField: String
    }

    private static func buildCtx(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> Ctx {
        let className = !table.className.isEmpty ? table.className : GenUtils.toPascalCase(GenUtils.stripTablePrefix(table.tableName))
        let businessName = !table.businessName.isEmpty ? table.businessName : GenUtils.toCamelCase(GenUtils.stripTablePrefix(table.tableName))
        let moduleName = !table.moduleName.isEmpty ? table.moduleName : "system"
        let functionName = !table.functionName.isEmpty ? table.functionName : (!table.tableComment.isEmpty ? table.tableComment : className)
        let pk = columns.first(where: { $0.isPk == "1" }) ?? columns.first
        let entityVar = className.isEmpty ? "entity" : (className.prefix(1).lowercased() + className.dropFirst())
        return Ctx(table: table, columns: columns, className: className, entityVar: entityVar,
                   businessName: businessName, moduleName: moduleName, functionName: functionName,
                   routePath: "\(moduleName)/\(businessName)", perm: "\(moduleName):\(businessName)",
                   pk: pk, pkField: pk?.javaField ?? "id")
    }

    private static func safe(_ str: String) -> String {
        str.replacingOccurrences(of: "'", with: "").replacingOccurrences(of: "\n", with: " ")
    }

    // 业务列：剔除主键与基类列
    private static func bizColumns(_ columns: [GenTableColumnVO]) -> [GenTableColumnVO] {
        columns.filter { $0.isPk != "1" && !GenUtils.isBaseColumn($0.columnName) }
    }

    // ========== Swift Models（VO + DTO） ==========
    static func renderModels(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        var l: [String] = []
        l.append("import Vapor")
        l.append("")
        l.append("// \(ctx.functionName)（对应表 \(table.tableName)）。raw SQL 列别名映射 VO，DTO 走 query/body 解码。")
        // 列表查询 DTO
        l.append("struct Req\(ctx.className)List: Content, Paginated {")
        l.append("    var pageNum: Int?")
        l.append("    var pageSize: Int?")
        for col in columns where col.isQuery == "1" && col.isPk != "1" {
            l.append("    var \(col.javaField): \(GenUtils.javaToSwiftType(col.javaType))?")
        }
        l.append("}")
        l.append("")
        // 新增/编辑 DTO
        l.append("struct ReqSave\(ctx.className): Content {")
        l.append("    var \(ctx.pkField): Int?")
        for col in bizColumns(columns) {
            let t = GenUtils.javaToSwiftType(col.javaType)
            l.append("    var \(col.javaField): \(t)?")
        }
        l.append("}")
        l.append("")
        // VO
        l.append("struct \(ctx.className)VO: Content {")
        if let pk = ctx.pk {
            l.append("    var \(ctx.pkField): \(GenUtils.javaToSwiftType(pk.javaType))")
        }
        for col in bizColumns(columns) {
            let t = GenUtils.javaToSwiftType(col.javaType)
            l.append("    var \(col.javaField): \(t)?")
        }
        l.append("}")
        l.append("")
        return l.joined(separator: "\n")
    }

    // ========== Swift Service（raw SQL） ==========
    static func renderService(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        let cols = columns.filter { !GenUtils.isBaseColumn($0.columnName) }
        let selectList = cols.map { $0.columnName == $0.javaField ? $0.columnName : "\($0.columnName) AS \($0.javaField)" }.joined(separator: ", ")
        var l: [String] = []
        l.append("import SQLKit")
        l.append("import Vapor")
        l.append("")
        l.append("// \(ctx.functionName)服务。raw SQL，显式列别名，绑定值用 \\(bind:) 防注入。")
        l.append("enum \(ctx.className)Service {")
        l.append("    static func list(_ req: Request, _ dto: Req\(ctx.className)List) async throws -> (rows: [\(ctx.className)VO], total: Int) {")
        l.append("        let sql = req.sql")
        l.append("        var whereFrag: SQLQueryString = \" WHERE 1 = 1\"")
        for col in columns where col.isQuery == "1" && col.isPk != "1" {
            if col.queryType == "LIKE" {
                l.append("        if let \(col.javaField) = dto.\(col.javaField), !\(col.javaField).isEmpty { whereFrag += \" AND \(col.columnName) LIKE \\(bind: \"%\\(\(col.javaField))%\")\" }")
            } else {
                l.append("        if let \(col.javaField) = dto.\(col.javaField) { whereFrag += \" AND \(col.columnName) = \\(bind: \(col.javaField))\" }")
            }
        }
        l.append("        var countQuery: SQLQueryString = \"SELECT COUNT(*) AS cnt FROM \(table.tableName)\"")
        l.append("        countQuery += whereFrag")
        l.append("        let total = try await sql.raw(countQuery).first()?.decode(column: \"cnt\", as: Int.self) ?? 0")
        l.append("        var rowsQuery: SQLQueryString = \"SELECT \(selectList) FROM \(table.tableName)\"")
        l.append("        rowsQuery += whereFrag")
        l.append("        rowsQuery += \" ORDER BY \(ctx.pkField) DESC\"")
        l.append("        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: \" LIMIT \\(dto.limit) OFFSET \\(dto.offset)\") }")
        l.append("        let rows = try await sql.raw(rowsQuery).all(decoding: \(ctx.className)VO.self)")
        l.append("        return (rows, total)")
        l.append("    }")
        l.append("")
        l.append("    static func findById(_ req: Request, id: Int) async throws -> \(ctx.className)VO? {")
        l.append("        let query: SQLQueryString = \"SELECT \(selectList) FROM \(table.tableName) WHERE \(ctx.pkField) = \\(bind: id) LIMIT 1\"")
        l.append("        return try await req.sql.raw(query).first(decoding: \(ctx.className)VO.self)")
        l.append("    }")
        l.append("")
        l.append("    static func delete(_ req: Request, ids: [Int]) async throws {")
        l.append("        if ids.isEmpty { return }")
        l.append("        var del: SQLQueryString = \"DELETE FROM \(table.tableName) WHERE \(ctx.pkField) IN (\"")
        l.append("        del += SqlUtil.inList(ids)")
        l.append("        del += \")\"")
        l.append("        _ = try await req.sql.raw(del).all()")
        l.append("    }")
        l.append("}")
        l.append("")
        return l.joined(separator: "\n")
    }

    // ========== Swift Controller（RouteCollection） ==========
    static func renderController(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        var l: [String] = []
        l.append("import Vapor")
        l.append("")
        l.append("// \(ctx.functionName)控制器（薄壳）：解码 DTO + 调 Service。权限串 \(ctx.perm):*。")
        l.append("struct \(ctx.className)Controller: RouteCollection {")
        l.append("    func boot(routes: RoutesBuilder) throws {")
        l.append("        let group = routes.grouped(\"\(ctx.moduleName)\", \"\(ctx.businessName)\")")
        l.append("        group.grouped(RequiresPermissions([\"\(ctx.perm):query\"])).get(\"list\", use: list)")
        l.append("        group.grouped(RequiresPermissions([\"\(ctx.perm):query\"])).get(\":\(ctx.pkField)\", use: detail)")
        l.append("        group.grouped(RequiresPermissions([\"\(ctx.perm):add\"])).post(use: add)")
        l.append("        group.grouped(RequiresPermissions([\"\(ctx.perm):edit\"])).put(use: update)")
        l.append("        group.grouped(RequiresPermissions([\"\(ctx.perm):remove\"])).delete(\":ids\", use: delete)")
        l.append("    }")
        l.append("")
        l.append("    func list(_ req: Request) async throws -> PageResponse<\(ctx.className)VO> {")
        l.append("        let dto = try req.query.decode(Req\(ctx.className)List.self)")
        l.append("        let (rows, total) = try await \(ctx.className)Service.list(req, dto)")
        l.append("        return PageResponse(rows: rows, total: total)")
        l.append("    }")
        l.append("")
        l.append("    func detail(_ req: Request) async throws -> OptionalDataResponse<\(ctx.className)VO> {")
        l.append("        guard let id = req.parameters.get(\"\(ctx.pkField)\", as: Int.self) else { throw apiError(\"参数错误\") }")
        l.append("        return OptionalDataResponse(try await \(ctx.className)Service.findById(req, id: id))")
        l.append("    }")
        l.append("")
        l.append("    func add(_ req: Request) async throws -> OkResponse {")
        l.append("        // TODO: 解码 ReqSave\(ctx.className) 后实现插入（脚手架仅生成骨架）")
        l.append("        _ = try req.content.decode(ReqSave\(ctx.className).self)")
        l.append("        return OkResponse()")
        l.append("    }")
        l.append("")
        l.append("    func update(_ req: Request) async throws -> OkResponse {")
        l.append("        // TODO: 解码 ReqSave\(ctx.className) 后实现更新（脚手架仅生成骨架）")
        l.append("        _ = try req.content.decode(ReqSave\(ctx.className).self)")
        l.append("        return OkResponse()")
        l.append("    }")
        l.append("")
        l.append("    func delete(_ req: Request) async throws -> OkResponse {")
        l.append("        try await \(ctx.className)Service.delete(req, ids: parseIds(req, \"ids\"))")
        l.append("        return OkResponse()")
        l.append("    }")
        l.append("}")
        l.append("")
        return l.joined(separator: "\n")
    }

    // ========== 路由注册说明（routes.swift 接线提示） ==========
    static func renderRoutes(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        var l: [String] = []
        l.append("// 在 routes.swift 的 protected 组内注册本控制器（JWT + 各端点权限串）：")
        l.append("//   try protected.register(collection: \(ctx.className)Controller())")
        l.append("")
        return l.joined(separator: "\n")
    }

    // ========== 前端 api（http_api.js） ==========
    static func renderApi(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        let c = ctx.className
        let p = ctx.routePath
        var l: [String] = []
        l.append("import request from '@/libs/request'")
        l.append("")
        l.append("// \(ctx.functionName)")
        l.append("export const list\(c) = (params) => request({ url: '/\(p)/list', method: 'GET', params })")
        l.append("export const get\(c) = (id) => request({ url: `/\(p)/${id}`, method: 'GET' })")
        l.append("export const add\(c) = (data) => request({ url: '/\(p)', method: 'POST', data })")
        l.append("export const update\(c) = (data) => request({ url: '/\(p)', method: 'PUT', data })")
        l.append("export const del\(c) = (ids) => request({ url: `/\(p)/${ids}`, method: 'DELETE' })")
        l.append("")
        return l.joined(separator: "\n")
    }

    // ========== 前端 Vue 页面（Element Plus + script setup） ==========
    static func renderVue(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        let c = ctx.className
        let queryCols = columns.filter { $0.isQuery == "1" && $0.isPk != "1" }
        let listCols = columns.filter { $0.isList == "1" && $0.isPk != "1" }
        let formCols = columns.filter { ($0.isInsert == "1" || $0.isEdit == "1") && $0.isPk != "1" }
        var l: [String] = []
        l.append("<template>")
        l.append("  <div class=\"app-container\">")
        l.append("    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\" v-show=\"showSearch\">")
        for col in queryCols {
            l.append("      <el-form-item label=\"\(safe(col.columnComment))\" prop=\"\(col.javaField)\">")
            l.append("        <el-input v-model=\"queryParams.\(col.javaField)\" placeholder=\"请输入\(safe(col.columnComment))\" clearable @keyup.enter=\"handleQuery\" />")
            l.append("      </el-form-item>")
        }
        l.append("      <el-form-item>")
        l.append("        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>")
        l.append("        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>")
        l.append("      </el-form-item>")
        l.append("    </el-form>")
        l.append("    <el-row :gutter=\"10\" class=\"mb8\">")
        l.append("      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['\(ctx.perm):add']\">新增</el-button></el-col>")
        l.append("      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['\(ctx.perm):remove']\">删除</el-button></el-col>")
        l.append("    </el-row>")
        l.append("    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">")
        l.append("      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />")
        for col in listCols {
            l.append("      <el-table-column label=\"\(safe(col.columnComment))\" align=\"center\" prop=\"\(col.javaField)\" />")
        }
        l.append("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">")
        l.append("        <template #default=\"scope\">")
        l.append("          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['\(ctx.perm):edit']\">修改</el-button>")
        l.append("          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['\(ctx.perm):remove']\">删除</el-button>")
        l.append("        </template>")
        l.append("      </el-table-column>")
        l.append("    </el-table>")
        l.append("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />")
        l.append("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>")
        l.append("      <el-form ref=\"formRef\" :model=\"form\" :rules=\"rules\" label-width=\"100px\">")
        for col in formCols {
            l.append("        <el-form-item label=\"\(safe(col.columnComment))\" prop=\"\(col.javaField)\">")
            if col.htmlType == "textarea" {
                l.append("          <el-input v-model=\"form.\(col.javaField)\" type=\"textarea\" placeholder=\"请输入\(safe(col.columnComment))\" />")
            } else {
                l.append("          <el-input v-model=\"form.\(col.javaField)\" placeholder=\"请输入\(safe(col.columnComment))\" />")
            }
            l.append("        </el-form-item>")
        }
        l.append("      </el-form>")
        l.append("      <template #footer>")
        l.append("        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>")
        l.append("        <el-button @click=\"cancel\">取 消</el-button>")
        l.append("      </template>")
        l.append("    </el-dialog>")
        l.append("  </div>")
        l.append("</template>")
        l.append("")
        l.append("<script setup>")
        l.append("import { list\(c), get\(c), add\(c), update\(c), del\(c) } from './http_api'")
        l.append("")
        l.append("const { proxy } = getCurrentInstance()")
        l.append("const list = ref([])")
        l.append("const open = ref(false)")
        l.append("const loading = ref(true)")
        l.append("const showSearch = ref(true)")
        l.append("const ids = ref([])")
        l.append("const total = ref(0)")
        l.append("const title = ref('')")
        let qInit = queryCols.map { "\($0.javaField): undefined" }.joined(separator: ", ")
        l.append("const queryParams = ref({ pageNum: 1, pageSize: 10\(qInit.isEmpty ? "" : ", " + qInit) })")
        l.append("const form = ref({})")
        l.append("const formRef = ref()")
        l.append("const queryRef = ref()")
        l.append("const rules = {}")
        l.append("")
        l.append("function getList() {")
        l.append("  loading.value = true")
        l.append("  list\(c)(queryParams.value).then((response) => {")
        l.append("    list.value = response.data.rows")
        l.append("    total.value = response.data.total")
        l.append("    loading.value = false")
        l.append("  })")
        l.append("}")
        l.append("function handleQuery() { queryParams.value.pageNum = 1; getList() }")
        l.append("function resetQuery() { proxy.resetForm('queryRef'); handleQuery() }")
        l.append("function handleSelectionChange(selection) { ids.value = selection.map((item) => item.\(ctx.pkField)) }")
        l.append("function reset() { form.value = {}; proxy.resetForm('formRef') }")
        l.append("function cancel() { open.value = false; reset() }")
        l.append("function handleAdd() { reset(); open.value = true; title.value = '新增\(ctx.functionName)' }")
        l.append("function handleUpdate(row) {")
        l.append("  reset()")
        l.append("  get\(c)(row.\(ctx.pkField)).then((response) => { form.value = response.data; open.value = true; title.value = '修改\(ctx.functionName)' })")
        l.append("}")
        l.append("function submitForm() {")
        l.append("  formRef.value.validate((valid) => {")
        l.append("    if (!valid) return")
        l.append("    const action = form.value.\(ctx.pkField) ? update\(c) : add\(c)")
        l.append("    action(form.value).then(() => {")
        l.append("      proxy.$modal.msgSuccess(form.value.\(ctx.pkField) ? '修改成功' : '新增成功')")
        l.append("      open.value = false")
        l.append("      getList()")
        l.append("    })")
        l.append("  })")
        l.append("}")
        l.append("function handleDelete(row) {")
        l.append("  const delIds = row ? [row.\(ctx.pkField)] : ids.value")
        l.append("  proxy.$modal.confirm('确认删除选中的\(ctx.functionName)？').then(() => {")
        l.append("    return del\(c)(delIds.join(','))")
        l.append("  }).then(() => { getList(); proxy.$modal.msgSuccess('删除成功') }).catch(() => {})")
        l.append("}")
        l.append("")
        l.append("getList()")
        l.append("</script>")
        l.append("")
        return l.joined(separator: "\n")
    }

    // ========== 菜单 SQL ==========
    static func renderSql(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> String {
        let ctx = buildCtx(table, columns)
        let parent = table.parentMenuId ?? 0
        var l: [String] = []
        l.append("-- \(ctx.functionName) 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）")
        l.append("-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面")
        l.append("INSERT INTO `sys_menu` (`menu_name`, `parent_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)")
        l.append("VALUES ('\(ctx.functionName)', \(parent), 1, '\(ctx.businessName)', '\(ctx.moduleName)/\(ctx.businessName)/index', 'C', '\(ctx.perm):list', '#');")
        l.append("-- 按钮权限(F)：parent_id 改成上面新建菜单的 menu_id")
        l.append("--   ('\(ctx.functionName)查询', @menuId, 1, 'F', '\(ctx.perm):query'),")
        l.append("--   ('\(ctx.functionName)新增', @menuId, 2, 'F', '\(ctx.perm):add'),")
        l.append("--   ('\(ctx.functionName)修改', @menuId, 3, 'F', '\(ctx.perm):edit'),")
        l.append("--   ('\(ctx.functionName)删除', @menuId, 4, 'F', '\(ctx.perm):remove');")
        l.append("")
        return l.joined(separator: "\n")
    }

    // 生成全部产物：返回 [相对路径: 源码]（对齐 NestJS/PHP renderAll 结构，后端目录为 server_swift）
    static func renderAll(_ table: GenTableVO, _ columns: [GenTableColumnVO]) -> [(path: String, content: String)] {
        let ctx = buildCtx(table, columns)
        let base = "\(ctx.moduleName)/\(ctx.businessName)"
        let cls = ctx.className
        // 用有序数组（zip 写入顺序确定，前端 preview 也用此序）
        return [
            ("servers_ref/server_swift/Models/\(cls)Models.swift", renderModels(table, columns)),
            ("servers_ref/server_swift/Services/\(cls)Service.swift", renderService(table, columns)),
            ("servers_ref/server_swift/Controllers/\(cls)Controller.swift", renderController(table, columns)),
            ("servers_ref/server_swift/\(base)/routes.txt", renderRoutes(table, columns)),
            ("ui/views/\(base)/index.vue", renderVue(table, columns)),
            ("ui/views/\(base)/http_api.js", renderApi(table, columns)),
            ("sql/\(ctx.businessName)_menu.sql", renderSql(table, columns)),
        ]
    }
}
