package gen

import (
	"fmt"
	"strings"

	"server_go/internal/base/gen/model"
)

// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码。产物面向 Go(Gin+GORM) 基座 + Vue3/ElementPlus
// 对齐 NestJS gen_templates.ts 的结构，但后端产物改为 Go

type genCtx struct {
	table        model.GenTable
	columns      []model.GenTableColumn
	className    string
	businessName string
	moduleName   string
	functionName string
	routePath    string
	perm         string
	pk           model.GenTableColumn
	pkField      string
}

func buildCtx(table model.GenTable, columns []model.GenTableColumn) genCtx {
	className := table.ClassName
	if className == "" {
		className = toPascalCase(stripTablePrefix(table.TblName))
	}
	businessName := table.BusinessName
	if businessName == "" {
		businessName = toCamelCase(stripTablePrefix(table.TblName))
	}
	moduleName := table.ModuleName
	if moduleName == "" {
		moduleName = "system"
	}
	functionName := table.FunctionName
	if functionName == "" {
		functionName = table.TableComment
	}
	if functionName == "" {
		functionName = className
	}
	var pk model.GenTableColumn
	found := false
	for _, c := range columns {
		if c.IsPk == "1" {
			pk = c
			found = true
			break
		}
	}
	if !found && len(columns) > 0 {
		pk = columns[0]
	}
	pkField := "id"
	if pk.JavaField != "" {
		pkField = pk.JavaField
	}
	return genCtx{
		table: table, columns: columns, className: className,
		businessName: businessName, moduleName: moduleName, functionName: functionName,
		routePath: moduleName + "/" + businessName, perm: moduleName + ":" + businessName,
		pk: pk, pkField: pkField,
	}
}

func safe(s string) string {
	s = strings.ReplaceAll(s, "'", "")
	return strings.ReplaceAll(s, "\n", " ")
}

// 业务列：剔除主键与基类列
func bizColumns(columns []model.GenTableColumn) []model.GenTableColumn {
	out := make([]model.GenTableColumn, 0, len(columns))
	for _, c := range columns {
		if c.IsPk != "1" && !IsBaseColumn(c.ColumnName) {
			out = append(out, c)
		}
	}
	return out
}

func queryColumns(columns []model.GenTableColumn) []model.GenTableColumn {
	out := make([]model.GenTableColumn, 0)
	for _, c := range columns {
		if c.IsQuery == "1" && c.IsPk != "1" {
			out = append(out, c)
		}
	}
	return out
}

// ========== Go model ==========
func renderGoModel(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	var b strings.Builder
	b.WriteString("package model\n\n")
	b.WriteString("import \"server_go/pkg/types\"\n\n")
	fmt.Fprintf(&b, "// %s 对应表 %s\n", ctx.className, table.TblName)
	fmt.Fprintf(&b, "type %s struct {\n", ctx.className)
	fmt.Fprintf(&b, "\t%s int `gorm:\"column:%s;primaryKey;autoIncrement\" json:\"%s\"`\n", toPascalCase(ctx.pk.ColumnName), ctx.pk.ColumnName, ctx.pkField)
	for _, col := range bizColumns(columns) {
		goType := javaToGoType(col.JavaType)
		field := toPascalCase(col.ColumnName)
		fmt.Fprintf(&b, "\t%s %s `gorm:\"column:%s\" json:\"%s\"`\n", field, goType, col.ColumnName, col.JavaField)
	}
	b.WriteString("\ttypes.SysBaseEntity\n")
	b.WriteString("}\n\n")
	fmt.Fprintf(&b, "func (%s) TableName() string { return \"%s\" }\n", ctx.className, table.TblName)
	return b.String()
}

// ========== Go service ==========
func renderGoService(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	var b strings.Builder
	b.WriteString("package " + ctx.businessName + "\n\n")
	b.WriteString("import (\n\t\"time\"\n\n\t\"gorm.io/gorm\"\n\n\t\"server_go/internal/biz/" + ctx.businessName + "/model\"\n\t\"server_go/pkg/types\"\n)\n\n")
	fmt.Fprintf(&b, "type %sService struct{ DB *gorm.DB }\n\n", ctx.className)
	fmt.Fprintf(&b, "func New%sService(db *gorm.DB) *%sService { return &%sService{DB: db} }\n\n", ctx.className, ctx.className, ctx.className)
	// list（带查询条件过滤，对齐 NestJS 生成器 queryType）
	qCols := queryColumns(columns)
	fmt.Fprintf(&b, "func (s *%sService) List(skip, take int, query map[string]string) ([]model.%s, int64, error) {\n", ctx.className, ctx.className)
	fmt.Fprintf(&b, "\tvar rows []model.%s\n\tvar total int64\n", ctx.className)
	fmt.Fprintf(&b, "\tq := s.DB.Model(&model.%s{})\n", ctx.className)
	for _, col := range qCols {
		if col.QueryType == "LIKE" {
			fmt.Fprintf(&b, "\tif v := query[\"%s\"]; v != \"\" {\n\t\tq = q.Where(\"%s LIKE ?\", \"%%\"+v+\"%%\")\n\t}\n", col.JavaField, col.ColumnName)
		} else {
			fmt.Fprintf(&b, "\tif v := query[\"%s\"]; v != \"\" {\n\t\tq = q.Where(\"%s = ?\", v)\n\t}\n", col.JavaField, col.ColumnName)
		}
	}
	b.WriteString("\tif err := q.Count(&total).Error; err != nil {\n\t\treturn nil, 0, err\n\t}\n")
	fmt.Fprintf(&b, "\terr := q.Order(\"%s DESC\").Offset(skip).Limit(take).Find(&rows).Error\n", ctx.pk.ColumnName)
	b.WriteString("\treturn rows, total, err\n}\n\n")
	// getById（对齐 NestJS 生成器 findById 详情接口）
	fmt.Fprintf(&b, "func (s *%sService) GetByID(id int) (model.%s, error) {\n", ctx.className, ctx.className)
	fmt.Fprintf(&b, "\tvar m model.%s\n\terr := s.DB.Where(\"%s = ?\", id).First(&m).Error\n\treturn m, err\n}\n\n", ctx.className, ctx.pk.ColumnName)
	// create
	fmt.Fprintf(&b, "func (s *%sService) Create(m *model.%s, operator string) error {\n", ctx.className, ctx.className)
	b.WriteString("\tnow := time.Now().UTC()\n\tm.CreateBy, m.UpdateBy = operator, operator\n")
	b.WriteString("\tm.CreateTime = types.FlexTime{Time: now}\n\tm.UpdateTime = types.FlexTime{Time: now}\n")
	b.WriteString("\treturn s.DB.Create(m).Error\n}\n\n")
	// update
	fmt.Fprintf(&b, "func (s *%sService) Update(m *model.%s, operator string) error {\n", ctx.className, ctx.className)
	b.WriteString("\tm.UpdateBy = operator\n\tm.UpdateTime = types.FlexTime{Time: time.Now().UTC()}\n")
	fmt.Fprintf(&b, "\treturn s.DB.Model(&model.%s{}).Where(\"%s = ?\", m.%s).Updates(m).Error\n}\n\n", ctx.className, ctx.pk.ColumnName, toPascalCase(ctx.pk.ColumnName))
	// delete
	fmt.Fprintf(&b, "func (s *%sService) Delete(ids []int) error {\n", ctx.className)
	fmt.Fprintf(&b, "\treturn s.DB.Where(\"%s IN ?\", ids).Delete(&model.%s{}).Error\n}\n", ctx.pk.ColumnName, ctx.className)
	return b.String()
}

// ========== Go handler ==========
func renderGoHandler(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	var b strings.Builder
	b.WriteString("package " + ctx.businessName + "\n\n")
	b.WriteString("import (\n\t\"strconv\"\n\t\"strings\"\n\n\t\"github.com/gin-gonic/gin\"\n\n\t\"server_go/internal/base/middleware\"\n\t\"server_go/internal/biz/" + ctx.businessName + "/model\"\n\t\"server_go/pkg/response\"\n)\n\n")
	fmt.Fprintf(&b, "type %sHandler struct{ Svc *%sService }\n\n", ctx.className, ctx.className)
	fmt.Fprintf(&b, "func New%sHandler(svc *%sService) *%sHandler { return &%sHandler{Svc: svc} }\n\n", ctx.className, ctx.className, ctx.className, ctx.className)
	// list
	fmt.Fprintf(&b, "func (h *%sHandler) List(c *gin.Context) {\n", ctx.className)
	b.WriteString("\tpageNum, _ := strconv.Atoi(c.DefaultQuery(\"pageNum\", \"1\"))\n\tpageSize, _ := strconv.Atoi(c.DefaultQuery(\"pageSize\", \"10\"))\n")
	b.WriteString("\tif pageNum < 1 {\n\t\tpageNum = 1\n\t}\n")
	qCols := queryColumns(columns)
	if len(qCols) > 0 {
		b.WriteString("\tquery := map[string]string{\n")
		for _, col := range qCols {
			fmt.Fprintf(&b, "\t\t\"%s\": c.Query(\"%s\"),\n", col.JavaField, col.JavaField)
		}
		b.WriteString("\t}\n")
	} else {
		b.WriteString("\tquery := map[string]string{}\n")
	}
	b.WriteString("\trows, total, err := h.Svc.List((pageNum-1)*pageSize, pageSize, query)\n\tif err != nil {\n\t\tresponse.Fail(c, \"查询失败\")\n\t\treturn\n\t}\n")
	b.WriteString("\tresponse.OkPage(c, rows, total)\n}\n\n")
	// getById（对齐 NestJS 生成器详情接口）
	fmt.Fprintf(&b, "func (h *%sHandler) GetByID(c *gin.Context) {\n", ctx.className)
	b.WriteString("\tid, _ := strconv.Atoi(c.Param(\"id\"))\n")
	b.WriteString("\tm, err := h.Svc.GetByID(id)\n\tif err != nil {\n\t\tresponse.Fail(c, \"记录不存在\")\n\t\treturn\n\t}\n\tresponse.Ok(c, m)\n}\n\n")
	// create
	fmt.Fprintf(&b, "func (h *%sHandler) Create(c *gin.Context) {\n", ctx.className)
	fmt.Fprintf(&b, "\tvar m model.%s\n\tif c.ShouldBindJSON(&m) != nil {\n\t\tresponse.Fail(c, \"参数错误\")\n\t\treturn\n\t}\n", ctx.className)
	b.WriteString("\tif err := h.Svc.Create(&m, middleware.GetUserName(c)); err != nil {\n\t\tresponse.Fail(c, \"创建失败\")\n\t\treturn\n\t}\n\tresponse.Created(c, m)\n}\n\n")
	// update
	fmt.Fprintf(&b, "func (h *%sHandler) Update(c *gin.Context) {\n", ctx.className)
	fmt.Fprintf(&b, "\tvar m model.%s\n\tif c.ShouldBindJSON(&m) != nil {\n\t\tresponse.Fail(c, \"参数错误\")\n\t\treturn\n\t}\n", ctx.className)
	b.WriteString("\tif err := h.Svc.Update(&m, middleware.GetUserName(c)); err != nil {\n\t\tresponse.Fail(c, \"更新失败\")\n\t\treturn\n\t}\n\tresponse.Ok(c)\n}\n\n")
	// delete
	fmt.Fprintf(&b, "func (h *%sHandler) Delete(c *gin.Context) {\n", ctx.className)
	b.WriteString("\tvar ids []int\n\tfor _, p := range strings.Split(c.Param(\"ids\"), \",\") {\n\t\tif n, err := strconv.Atoi(strings.TrimSpace(p)); err == nil {\n\t\t\tids = append(ids, n)\n\t\t}\n\t}\n")
	b.WriteString("\tif err := h.Svc.Delete(ids); err != nil {\n\t\tresponse.Fail(c, \"删除失败\")\n\t\treturn\n\t}\n\tresponse.Ok(c)\n}\n")
	return b.String()
}

// ========== Go routes ==========
func renderGoRoutes(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	var b strings.Builder
	b.WriteString("package " + ctx.businessName + "\n\n")
	b.WriteString("import (\n\t\"github.com/gin-gonic/gin\"\n\t\"gorm.io/gorm\"\n\n\t\"server_go/internal/base/middleware\"\n)\n\n")
	b.WriteString("// RegisterRoutes 注册 " + ctx.functionName + " 路由（auth 为已套 JWTAuth 的组）\n")
	b.WriteString("func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB) {\n")
	fmt.Fprintf(&b, "\th := New%sHandler(New%sService(db))\n", ctx.className, ctx.className)
	b.WriteString("\tperm := func(p string) gin.HandlerFunc { return middleware.RequiresPermissions([]string{p}, \"OR\") }\n")
	fmt.Fprintf(&b, "\tg := auth.Group(\"/%s\")\n", ctx.routePath)
	fmt.Fprintf(&b, "\tg.GET(\"/list\", perm(\"%s:query\"), h.List)\n", ctx.perm)
	fmt.Fprintf(&b, "\tg.GET(\"/:id\", perm(\"%s:query\"), h.GetByID)\n", ctx.perm)
	fmt.Fprintf(&b, "\tg.POST(\"\", perm(\"%s:add\"), h.Create)\n", ctx.perm)
	fmt.Fprintf(&b, "\tg.PUT(\"\", perm(\"%s:edit\"), h.Update)\n", ctx.perm)
	fmt.Fprintf(&b, "\tg.DELETE(\"/:ids\", perm(\"%s:remove\"), h.Delete)\n", ctx.perm)
	b.WriteString("}\n")
	return b.String()
}

// ========== 前端 api ==========
func renderApi(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	C := ctx.className
	p := ctx.routePath
	var b strings.Builder
	b.WriteString("import request from '@/libs/request'\n\n")
	fmt.Fprintf(&b, "// %s\n", ctx.functionName)
	fmt.Fprintf(&b, "export const list%sApi = (params) => request({ url: '/%s/list', method: 'GET', params })\n", C, p)
	fmt.Fprintf(&b, "export const get%sApi = (id) => request({ url: `/%s/${id}`, method: 'GET' })\n", C, p)
	fmt.Fprintf(&b, "export const create%sApi = (data) => request({ url: '/%s', method: 'POST', data })\n", C, p)
	fmt.Fprintf(&b, "export const update%sApi = (data) => request({ url: '/%s', method: 'PUT', data })\n", C, p)
	fmt.Fprintf(&b, "export const delete%sApi = (ids) => request({ url: `/%s/${ids}`, method: 'DELETE' })\n", C, p)
	return b.String()
}

// ========== 前端 Vue 页面 ==========
func renderVue(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	C := ctx.className
	var listCols, formCols []model.GenTableColumn
	for _, c := range columns {
		if c.IsPk == "1" {
			continue
		}
		if c.IsList == "1" {
			listCols = append(listCols, c)
		}
		if c.IsInsert == "1" || c.IsEdit == "1" {
			formCols = append(formCols, c)
		}
	}
	var b strings.Builder
	b.WriteString("<template>\n  <div class=\"app-container\">\n")
	// 搜索栏（查询列）
	queryCols := queryColumns(columns)
	if len(queryCols) > 0 {
		b.WriteString("    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\">\n")
		for _, col := range queryCols {
			fmt.Fprintf(&b, "      <el-form-item label=\"%s\" prop=\"%s\">\n", safe(col.ColumnComment), col.JavaField)
			fmt.Fprintf(&b, "        <el-input v-model=\"queryParams.%s\" placeholder=\"请输入%s\" clearable @keyup.enter=\"handleQuery\" />\n", col.JavaField, safe(col.ColumnComment))
			b.WriteString("      </el-form-item>\n")
		}
		b.WriteString("      <el-form-item>\n        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>\n        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>\n      </el-form-item>\n    </el-form>\n")
	}
	b.WriteString("    <el-row :gutter=\"10\" class=\"mb-2\">\n")
	fmt.Fprintf(&b, "      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['%s:add']\">新增</el-button></el-col>\n", ctx.perm)
	b.WriteString("    </el-row>\n")
	b.WriteString("    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">\n")
	b.WriteString("      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />\n")
	for _, col := range listCols {
		fmt.Fprintf(&b, "      <el-table-column label=\"%s\" align=\"center\" prop=\"%s\" />\n", safe(col.ColumnComment), col.JavaField)
	}
	b.WriteString("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">\n        <template #default=\"scope\">\n")
	fmt.Fprintf(&b, "          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['%s:edit']\">修改</el-button>\n", ctx.perm)
	fmt.Fprintf(&b, "          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['%s:remove']\">删除</el-button>\n", ctx.perm)
	b.WriteString("        </template>\n      </el-table-column>\n    </el-table>\n")
	b.WriteString("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />\n")
	b.WriteString("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>\n")
	b.WriteString("      <el-form ref=\"formRef\" :model=\"form\" label-width=\"100px\">\n")
	for _, col := range formCols {
		fmt.Fprintf(&b, "        <el-form-item label=\"%s\" prop=\"%s\">\n", safe(col.ColumnComment), col.JavaField)
		if col.HtmlType == "textarea" {
			fmt.Fprintf(&b, "          <el-input v-model=\"form.%s\" type=\"textarea\" placeholder=\"请输入%s\" />\n", col.JavaField, safe(col.ColumnComment))
		} else {
			fmt.Fprintf(&b, "          <el-input v-model=\"form.%s\" placeholder=\"请输入%s\" />\n", col.JavaField, safe(col.ColumnComment))
		}
		b.WriteString("        </el-form-item>\n")
	}
	b.WriteString("      </el-form>\n      <template #footer>\n        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>\n        <el-button @click=\"cancel\">取 消</el-button>\n      </template>\n    </el-dialog>\n  </div>\n</template>\n\n")
	b.WriteString("<script setup>\n")
	fmt.Fprintf(&b, "import { list%sApi, create%sApi, update%sApi, delete%sApi } from './http_api'\n\n", C, C, C, C)
	b.WriteString("const { proxy } = getCurrentInstance()\n")
	b.WriteString("const list = ref([])\nconst open = ref(false)\nconst loading = ref(true)\nconst ids = ref([])\nconst total = ref(0)\nconst title = ref('')\n")
	qInit := ""
	for _, col := range queryCols {
		qInit += ", " + col.JavaField + ": undefined"
	}
	fmt.Fprintf(&b, "const queryParams = ref({ pageNum: 1, pageSize: 10%s })\nconst form = ref({})\nconst formRef = ref()\nconst queryRef = ref()\n\n", qInit)
	b.WriteString("function getList() {\n  loading.value = true\n")
	fmt.Fprintf(&b, "  list%sApi(queryParams.value).then((response) => {\n    list.value = response.data.rows\n    total.value = response.data.total\n    loading.value = false\n  })\n}\n", C)
	b.WriteString("function handleQuery() { queryParams.value.pageNum = 1; getList() }\n")
	b.WriteString("function resetQuery() { proxy.resetForm('queryRef'); handleQuery() }\n")
	fmt.Fprintf(&b, "function handleSelectionChange(selection) { ids.value = selection.map((item) => item.%s) }\n", ctx.pkField)
	b.WriteString("function reset() { form.value = {}; proxy.resetForm('formRef') }\n")
	b.WriteString("function cancel() { open.value = false; reset() }\n")
	fmt.Fprintf(&b, "function handleAdd() { reset(); open.value = true; title.value = '新增%s' }\n", ctx.functionName)
	fmt.Fprintf(&b, "function handleUpdate(row) { reset(); form.value = { ...row }; open.value = true; title.value = '修改%s' }\n", ctx.functionName)
	b.WriteString("function submitForm() {\n")
	fmt.Fprintf(&b, "  const action = form.value.%s ? update%sApi : create%sApi\n", ctx.pkField, C, C)
	b.WriteString("  action(form.value).then(() => {\n")
	fmt.Fprintf(&b, "    proxy.$modal.msgSuccess(form.value.%s ? '修改成功' : '新增成功')\n", ctx.pkField)
	b.WriteString("    open.value = false\n    getList()\n  })\n}\n")
	b.WriteString("function handleDelete(row) {\n")
	fmt.Fprintf(&b, "  const delIds = row ? [row.%s] : ids.value\n", ctx.pkField)
	fmt.Fprintf(&b, "  proxy.$modal.confirm('确认删除选中的%s？').then(() => {\n    return delete%sApi(delIds.join(','))\n  }).then(() => { getList(); proxy.$modal.msgSuccess('删除成功') }).catch(() => {})\n}\n", ctx.functionName, C)
	b.WriteString("\ngetList()\n</script>\n")
	return b.String()
}

// ========== 菜单 SQL ==========
func renderSql(table model.GenTable, columns []model.GenTableColumn) string {
	ctx := buildCtx(table, columns)
	parent := 0
	if table.ParentMenuID != nil {
		parent = *table.ParentMenuID
	}
	var b strings.Builder
	fmt.Fprintf(&b, "-- %s 菜单与按钮权限（菜单ID 按本项目实际取值调整）\n", ctx.functionName)
	b.WriteString("INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)\n")
	fmt.Fprintf(&b, "VALUES ('%s', %d, 1, '%s', '%s/%s/index', 'C', '%s:list', '#');\n", ctx.functionName, parent, ctx.businessName, ctx.moduleName, ctx.businessName, ctx.perm)
	return b.String()
}

// RenderAll 生成全部产物：返回 { 相对路径: 源码 }
func RenderAll(table model.GenTable, columns []model.GenTableColumn) map[string]string {
	ctx := buildCtx(table, columns)
	base := ctx.moduleName + "/" + ctx.businessName
	return map[string]string{
		fmt.Sprintf("server_go/%s/model/%s.go", base, ctx.businessName): renderGoModel(table, columns),
		fmt.Sprintf("server_go/%s/service.go", base):                    renderGoService(table, columns),
		fmt.Sprintf("server_go/%s/handler.go", base):                    renderGoHandler(table, columns),
		fmt.Sprintf("server_go/%s/routes.go", base):                     renderGoRoutes(table, columns),
		fmt.Sprintf("ui/views/%s/index.vue", base):                      renderVue(table, columns),
		fmt.Sprintf("ui/views/%s/http_api.js", base):                    renderApi(table, columns),
		fmt.Sprintf("sql/%s_menu.sql", ctx.businessName):                renderSql(table, columns),
	}
}
