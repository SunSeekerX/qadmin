package com.qadmin.modules.tool.gen

// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串。
// 产物面向 qadmin 技术栈：Kotlin 后端(entity/mapper/dto/service/controller，对齐本项目 system/post 风格) + Vue3/ElementPlus + 前端 api + 菜单 SQL。
// 字段映射尽量对齐 NestJS gen_templates.ts（同一套 GenTable/列配置语义）。
object GenTemplates {

    // 模板渲染上下文
    private class Ctx(
        val table: GenTableEntity,
        val columns: List<GenTableColumnEntity>,
        val className: String,
        val entityVar: String,
        val businessName: String,
        val moduleName: String,
        val functionName: String,
        val routePath: String,
        val perm: String,
        val pk: GenTableColumnEntity?,
        val pkField: String,
    )

    private fun buildCtx(table: GenTableEntity, columns: List<GenTableColumnEntity>): Ctx {
        val rawName = table.tableName ?: ""
        val className = table.className?.takeIf { it.isNotBlank() } ?: GenUtils.toPascalCase(GenUtils.stripTablePrefix(rawName))
        val businessName = table.businessName?.takeIf { it.isNotBlank() } ?: GenUtils.toCamelCase(GenUtils.stripTablePrefix(rawName))
        val moduleName = table.moduleName?.takeIf { it.isNotBlank() } ?: "system"
        val functionName = table.functionName?.takeIf { it.isNotBlank() } ?: table.tableComment?.takeIf { it.isNotBlank() } ?: className
        val pk = columns.firstOrNull { it.isPk == "1" } ?: columns.firstOrNull()
        return Ctx(
            table = table,
            columns = columns,
            className = className,
            entityVar = if (className.isEmpty()) className else className[0].lowercaseChar() + className.substring(1),
            businessName = businessName,
            moduleName = moduleName,
            functionName = functionName,
            routePath = "$moduleName/$businessName",
            perm = "$moduleName:$businessName",
            pk = pk,
            pkField = pk?.javaField?.takeIf { it.isNotBlank() } ?: "id",
        )
    }

    private fun safe(str: String?): String = (str ?: "").replace("'", "").replace("\n", " ")

    // 业务列：剔除主键与基类列
    private fun bizColumns(columns: List<GenTableColumnEntity>): List<GenTableColumnEntity> =
        columns.filter { it.isPk != "1" && it.columnName !in GenUtils.BASE_COLUMNS }

    // ========== Kotlin entity（对齐 system/post 风格：继承 BaseEntity + @TableName + @TableId）==========
    private fun renderEntity(ctx: Ctx): String {
        val L = ArrayList<String>()
        L.add("import com.baomidou.mybatisplus.annotation.IdType")
        L.add("import com.baomidou.mybatisplus.annotation.TableId")
        L.add("import com.baomidou.mybatisplus.annotation.TableName")
        L.add("import com.qadmin.common.BaseEntity")
        L.add("")
        L.add("// ${ctx.functionName}，对应表 ${ctx.table.tableName}")
        L.add("@TableName(\"${ctx.table.tableName}\")")
        L.add("class ${ctx.className}Entity : BaseEntity() {")
        val pkType = GenUtils.javaToKotlinType(ctx.pk?.javaType ?: "Long")
        L.add("    @TableId(value = \"${ctx.pk?.columnName ?: "id"}\", type = IdType.AUTO)")
        L.add("    var ${ctx.pkField}: $pkType? = null")
        for (col in bizColumns(ctx.columns)) {
            val ktType = GenUtils.javaToKotlinType(col.javaType ?: "String")
            L.add("    // ${col.columnComment ?: col.columnName}")
            L.add("    var ${col.javaField}: $ktType? = null")
        }
        L.add("}")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== Kotlin mapper ==========
    private fun renderMapper(ctx: Ctx): String {
        val L = ArrayList<String>()
        L.add("import com.baomidou.mybatisplus.core.mapper.BaseMapper")
        L.add("import org.apache.ibatis.annotations.Mapper")
        L.add("")
        L.add("@Mapper")
        L.add("interface ${ctx.className}Mapper : BaseMapper<${ctx.className}Entity>")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== Kotlin dto（分页查询参数，对齐 PostListDto 风格）==========
    private fun renderDto(ctx: Ctx): String {
        val L = ArrayList<String>()
        L.add("import com.qadmin.common.PageQuery")
        L.add("")
        L.add("// ${ctx.functionName}分页查询参数")
        L.add("class ${ctx.className}ListDto : PageQuery() {")
        val queryCols = ctx.columns.filter { it.isQuery == "1" && it.isPk != "1" }
        for (col in queryCols) {
            val ktType = GenUtils.javaToKotlinType(col.javaType ?: "String")
            L.add("    var ${col.javaField}: $ktType? = null")
        }
        L.add("}")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== Kotlin service（对齐 PostService 风格：QueryWrapper 字符串列名）==========
    private fun renderService(ctx: Ctx): String {
        val mapper = "${ctx.entityVar}Mapper"
        val L = ArrayList<String>()
        L.add("import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper")
        L.add("import com.baomidou.mybatisplus.extension.plugins.pagination.Page")
        L.add("import com.qadmin.common.ApiException")
        L.add("import org.springframework.stereotype.Service")
        L.add("")
        L.add("// ${ctx.functionName}服务。审计列由 MetaObjectHandler 自动填充。")
        L.add("@Service")
        L.add("class ${ctx.className}Service(private val $mapper: ${ctx.className}Mapper) {")
        L.add("")
        L.add("    // 分页查询")
        L.add("    fun list(dto: ${ctx.className}ListDto): Pair<List<${ctx.className}Entity>, Long> {")
        L.add("        val page: Page<${ctx.className}Entity> = dto.toPage()")
        L.add("        val result = $mapper.selectPage(page, buildWrapper(dto))")
        L.add("        return result.records to result.total")
        L.add("    }")
        L.add("")
        L.add("    private fun buildWrapper(dto: ${ctx.className}ListDto): QueryWrapper<${ctx.className}Entity> {")
        L.add("        val wrapper = QueryWrapper<${ctx.className}Entity>()")
        for (col in ctx.columns.filter { it.isQuery == "1" && it.isPk != "1" }) {
            val javaType = col.javaType ?: "String"
            if (javaType == "String") {
                if (col.queryType == "LIKE") {
                    L.add("        if (!dto.${col.javaField}.isNullOrBlank()) wrapper.like(\"${col.columnName}\", dto.${col.javaField})")
                } else {
                    L.add("        if (!dto.${col.javaField}.isNullOrBlank()) wrapper.eq(\"${col.columnName}\", dto.${col.javaField})")
                }
            } else {
                L.add("        if (dto.${col.javaField} != null) wrapper.eq(\"${col.columnName}\", dto.${col.javaField})")
            }
        }
        L.add("        return wrapper")
        L.add("    }")
        L.add("")
        val pkType = GenUtils.javaToKotlinType(ctx.pk?.javaType ?: "Long")
        L.add("    fun findById(${ctx.pkField}: $pkType): ${ctx.className}Entity? = $mapper.selectById(${ctx.pkField})")
        L.add("")
        L.add("    // 新增")
        L.add("    fun create(entity: ${ctx.className}Entity) {")
        L.add("        entity.${ctx.pkField} = null")
        L.add("        $mapper.insert(entity)")
        L.add("    }")
        L.add("")
        L.add("    // 修改")
        L.add("    fun update(entity: ${ctx.className}Entity) {")
        L.add("        entity.${ctx.pkField} ?: throw ApiException(\"${ctx.functionName}不存在\")")
        L.add("        $mapper.updateById(entity)")
        L.add("    }")
        L.add("")
        L.add("    // 批量删除（物理删除）")
        L.add("    fun delete(ids: List<$pkType>) {")
        L.add("        if (ids.isEmpty()) return")
        L.add("        $mapper.deleteByIds(ids)")
        L.add("    }")
        L.add("}")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== Kotlin controller（对齐 PostController 风格）==========
    private fun renderController(ctx: Ctx): String {
        val svc = "${ctx.entityVar}Service"
        val pkType = GenUtils.javaToKotlinType(ctx.pk?.javaType ?: "Long")
        val parseFn = if (pkType == "Long") "toLongOrNull" else "toIntOrNull"
        val L = ArrayList<String>()
        L.add("import com.qadmin.common.AjaxResult")
        L.add("import com.qadmin.common.BusinessType")
        L.add("import com.qadmin.common.DataObj")
        L.add("import com.qadmin.common.Log")
        L.add("import com.qadmin.common.RepeatSubmit")
        L.add("import com.qadmin.common.RequiresPermissions")
        L.add("import org.springframework.web.bind.annotation.DeleteMapping")
        L.add("import org.springframework.web.bind.annotation.GetMapping")
        L.add("import org.springframework.web.bind.annotation.ModelAttribute")
        L.add("import org.springframework.web.bind.annotation.PathVariable")
        L.add("import org.springframework.web.bind.annotation.PostMapping")
        L.add("import org.springframework.web.bind.annotation.PutMapping")
        L.add("import org.springframework.web.bind.annotation.RequestBody")
        L.add("import org.springframework.web.bind.annotation.RequestMapping")
        L.add("import org.springframework.web.bind.annotation.RestController")
        L.add("")
        L.add("// ${ctx.functionName}管理控制器。前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。")
        L.add("@RestController")
        L.add("@RequestMapping(\"/${ctx.routePath}\")")
        L.add("class ${ctx.className}Controller(private val $svc: ${ctx.className}Service) {")
        L.add("")
        L.add("    // 分页查询")
        L.add("    @GetMapping(\"/list\")")
        L.add("    @RequiresPermissions([\"${ctx.perm}:query\"])")
        L.add("    fun list(@ModelAttribute query: ${ctx.className}ListDto): Any? {")
        L.add("        val (rows, total) = $svc.list(query)")
        L.add("        return AjaxResult.page(rows, total)")
        L.add("    }")
        L.add("")
        L.add("    // 详情")
        L.add("    @GetMapping(\"/{${ctx.pkField}}\")")
        L.add("    @RequiresPermissions([\"${ctx.perm}:query\"])")
        L.add("    fun getById(@PathVariable ${ctx.pkField}: $pkType): Any? = DataObj.create($svc.findById(${ctx.pkField}))")
        L.add("")
        L.add("    // 新增")
        L.add("    @PostMapping")
        L.add("    @RequiresPermissions([\"${ctx.perm}:add\"])")
        L.add("    @RepeatSubmit")
        L.add("    @Log(title = \"${ctx.functionName}\", businessType = BusinessType.INSERT)")
        L.add("    fun create(@RequestBody entity: ${ctx.className}Entity): Any? {")
        L.add("        $svc.create(entity)")
        L.add("        return null")
        L.add("    }")
        L.add("")
        L.add("    // 修改")
        L.add("    @PutMapping")
        L.add("    @RequiresPermissions([\"${ctx.perm}:edit\"])")
        L.add("    @RepeatSubmit")
        L.add("    @Log(title = \"${ctx.functionName}\", businessType = BusinessType.UPDATE)")
        L.add("    fun update(@RequestBody entity: ${ctx.className}Entity): Any? {")
        L.add("        $svc.update(entity)")
        L.add("        return null")
        L.add("    }")
        L.add("")
        L.add("    // 批量删除")
        L.add("    @DeleteMapping(\"/{ids}\")")
        L.add("    @RequiresPermissions([\"${ctx.perm}:remove\"])")
        L.add("    @Log(title = \"${ctx.functionName}\", businessType = BusinessType.DELETE)")
        L.add("    fun delete(@PathVariable ids: String): Any? {")
        L.add("        $svc.delete(ids.split(\",\").mapNotNull { it.trim().$parseFn() })")
        L.add("        return null")
        L.add("    }")
        L.add("}")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== 前端 api（就地 http_api.js）==========
    private fun renderApi(ctx: Ctx): String {
        val c = ctx.className
        val p = ctx.routePath
        val L = ArrayList<String>()
        L.add("import request from '@/libs/request'")
        L.add("")
        L.add("// ${ctx.functionName}")
        L.add("export const list$c = (params) => request({ url: '/$p/list', method: 'GET', params })")
        L.add("export const get$c = (id) => request({ url: `/$p/\${id}`, method: 'GET' })")
        L.add("export const add$c = (data) => request({ url: '/$p', method: 'POST', data })")
        L.add("export const update$c = (data) => request({ url: '/$p', method: 'PUT', data })")
        L.add("export const del$c = (ids) => request({ url: `/$p/\${ids}`, method: 'DELETE' })")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== 前端 Vue 页面（Element Plus + script setup）==========
    private fun renderVue(ctx: Ctx): String {
        val c = ctx.className
        val queryCols = ctx.columns.filter { it.isQuery == "1" && it.isPk != "1" }
        val listCols = ctx.columns.filter { it.isList == "1" && it.isPk != "1" }
        val formCols = ctx.columns.filter { (it.isInsert == "1" || it.isEdit == "1") && it.isPk != "1" }
        val L = ArrayList<String>()
        L.add("<template>")
        L.add("  <div class=\"app-container\">")
        L.add("    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\" v-show=\"showSearch\">")
        for (col in queryCols) {
            L.add("      <el-form-item label=\"${safe(col.columnComment)}\" prop=\"${col.javaField}\">")
            L.add("        <el-input v-model=\"queryParams.${col.javaField}\" placeholder=\"请输入${safe(col.columnComment)}\" clearable @keyup.enter=\"handleQuery\" />")
            L.add("      </el-form-item>")
        }
        L.add("      <el-form-item>")
        L.add("        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>")
        L.add("        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>")
        L.add("      </el-form-item>")
        L.add("    </el-form>")
        L.add("    <el-row :gutter=\"10\" class=\"mb8\">")
        L.add("      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['${ctx.perm}:add']\">新增</el-button></el-col>")
        L.add("      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['${ctx.perm}:remove']\">删除</el-button></el-col>")
        L.add("    </el-row>")
        L.add("    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">")
        L.add("      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />")
        for (col in listCols) {
            L.add("      <el-table-column label=\"${safe(col.columnComment)}\" align=\"center\" prop=\"${col.javaField}\" />")
        }
        L.add("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">")
        L.add("        <template #default=\"scope\">")
        L.add("          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['${ctx.perm}:edit']\">修改</el-button>")
        L.add("          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['${ctx.perm}:remove']\">删除</el-button>")
        L.add("        </template>")
        L.add("      </el-table-column>")
        L.add("    </el-table>")
        L.add("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />")
        L.add("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>")
        L.add("      <el-form ref=\"formRef\" :model=\"form\" :rules=\"rules\" label-width=\"100px\">")
        for (col in formCols) {
            L.add("        <el-form-item label=\"${safe(col.columnComment)}\" prop=\"${col.javaField}\">")
            if (col.htmlType == "textarea") {
                L.add("          <el-input v-model=\"form.${col.javaField}\" type=\"textarea\" placeholder=\"请输入${safe(col.columnComment)}\" />")
            } else {
                L.add("          <el-input v-model=\"form.${col.javaField}\" placeholder=\"请输入${safe(col.columnComment)}\" />")
            }
            L.add("        </el-form-item>")
        }
        L.add("      </el-form>")
        L.add("      <template #footer>")
        L.add("        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>")
        L.add("        <el-button @click=\"cancel\">取 消</el-button>")
        L.add("      </template>")
        L.add("    </el-dialog>")
        L.add("  </div>")
        L.add("</template>")
        L.add("")
        L.add("<script setup>")
        L.add("import { list$c, get$c, add$c, update$c, del$c } from './http_api'")
        L.add("")
        L.add("const { proxy } = getCurrentInstance()")
        L.add("const list = ref([])")
        L.add("const open = ref(false)")
        L.add("const loading = ref(true)")
        L.add("const showSearch = ref(true)")
        L.add("const ids = ref([])")
        L.add("const total = ref(0)")
        L.add("const title = ref('')")
        val qInit = queryCols.joinToString(", ") { "${it.javaField}: undefined" }
        L.add("const queryParams = ref({ pageNum: 1, pageSize: 10${if (qInit.isNotEmpty()) ", $qInit" else ""} })")
        L.add("const form = ref({})")
        L.add("const formRef = ref()")
        L.add("const queryRef = ref()")
        L.add("const rules = {}")
        L.add("")
        L.add("function getList() {")
        L.add("  loading.value = true")
        L.add("  list$c(queryParams.value).then((response) => {")
        L.add("    list.value = response.rows")
        L.add("    total.value = response.total")
        L.add("    loading.value = false")
        L.add("  })")
        L.add("}")
        L.add("function handleQuery() { queryParams.value.pageNum = 1; getList() }")
        L.add("function resetQuery() { proxy.resetForm(\"queryRef\"); handleQuery() }")
        L.add("function handleSelectionChange(selection) { ids.value = selection.map((item) => item.${ctx.pkField}) }")
        L.add("function reset() { form.value = {}; proxy.resetForm(\"formRef\") }")
        L.add("function cancel() { open.value = false; reset() }")
        L.add("function handleAdd() { reset(); open.value = true; title.value = \"新增${ctx.functionName}\" }")
        L.add("function handleUpdate(row) {")
        L.add("  reset()")
        L.add("  get$c(row.${ctx.pkField}).then((response) => { form.value = response.data; open.value = true; title.value = \"修改${ctx.functionName}\" })")
        L.add("}")
        L.add("function submitForm() {")
        L.add("  formRef.value.validate((valid) => {")
        L.add("    if (!valid) return")
        L.add("    const action = form.value.${ctx.pkField} ? update$c : add$c")
        L.add("    action(form.value).then(() => {")
        L.add("      proxy.\$modal.msgSuccess(form.value.${ctx.pkField} ? \"修改成功\" : \"新增成功\")")
        L.add("      open.value = false")
        L.add("      getList()")
        L.add("    })")
        L.add("  })")
        L.add("}")
        L.add("function handleDelete(row) {")
        L.add("  const delIds = row ? [row.${ctx.pkField}] : ids.value")
        L.add("  proxy.\$modal.confirm(\"确认删除选中的${ctx.functionName}？\").then(() => {")
        L.add("    return del$c(delIds.join(\",\"))")
        L.add("  }).then(() => { getList(); proxy.\$modal.msgSuccess(\"删除成功\") }).catch(() => {})")
        L.add("}")
        L.add("")
        L.add("getList()")
        L.add("</script>")
        L.add("")
        return L.joinToString("\n")
    }

    // ========== 菜单 SQL ==========
    private fun renderSql(ctx: Ctx): String {
        val parent = ctx.table.parentMenuId ?: 0
        val L = ArrayList<String>()
        L.add("-- ${ctx.functionName} 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）")
        L.add("-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面")
        L.add("INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)")
        L.add("VALUES ('${ctx.functionName}', $parent, 1, '${ctx.businessName}', '${ctx.moduleName}/${ctx.businessName}/index', 'C', '${ctx.perm}:list', '#');")
        L.add("-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id")
        L.add("-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES")
        L.add("--   ('${ctx.functionName}查询', @menuId, 1, 'F', '${ctx.perm}:query'),")
        L.add("--   ('${ctx.functionName}新增', @menuId, 2, 'F', '${ctx.perm}:add'),")
        L.add("--   ('${ctx.functionName}修改', @menuId, 3, 'F', '${ctx.perm}:edit'),")
        L.add("--   ('${ctx.functionName}删除', @menuId, 4, 'F', '${ctx.perm}:remove');")
        L.add("")
        return L.joinToString("\n")
    }

    // 生成全部产物：返回 { 相对路径: 源码 }（保持插入顺序）
    fun renderAll(table: GenTableEntity, columns: List<GenTableColumnEntity>): LinkedHashMap<String, String> {
        val ctx = buildCtx(table, columns)
        val base = "${ctx.moduleName}/${ctx.businessName}"
        val out = LinkedHashMap<String, String>()
        out["servers_ref/server_kotlin/$base/${ctx.className}Entity.kt"] = renderEntity(ctx)
        out["servers_ref/server_kotlin/$base/${ctx.className}Mapper.kt"] = renderMapper(ctx)
        out["servers_ref/server_kotlin/$base/${ctx.className}Dto.kt"] = renderDto(ctx)
        out["servers_ref/server_kotlin/$base/${ctx.className}Service.kt"] = renderService(ctx)
        out["servers_ref/server_kotlin/$base/${ctx.className}Controller.kt"] = renderController(ctx)
        out["ui/views/$base/index.vue"] = renderVue(ctx)
        out["ui/views/$base/http_api.js"] = renderApi(ctx)
        out["sql/${ctx.businessName}_menu.sql"] = renderSql(ctx)
        return out
    }
}
