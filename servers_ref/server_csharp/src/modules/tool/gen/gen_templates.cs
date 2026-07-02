using QAdmin.Entities;

namespace QAdmin.Modules.Tool;

// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串。逐字对齐 NestJS gen_templates.ts
// 产物面向 qadmin 技术栈：NestJS(entity/dto/service/controller/module) + Vue3/ElementPlus + llysc 风格 api + 菜单 SQL
public static class GenTemplates
{
    private sealed class Ctx
    {
        public GenTable Table = null!;
        public List<GenTableColumn> Columns = null!;
        public string ClassName = "";
        public string EntityVar = "";
        public string BusinessName = "";
        public string ModuleName = "";
        public string FunctionName = "";
        public string RoutePath = "";
        public string Perm = "";
        public GenTableColumn Pk = null!;
        public string PkField = "";
    }

    private static Ctx BuildCtx(GenTable table, List<GenTableColumn> columns)
    {
        var className = !string.IsNullOrEmpty(table.ClassName) ? table.ClassName : GenUtils.ToPascalCase(GenUtils.StripTablePrefix(table.TableName));
        var businessName = !string.IsNullOrEmpty(table.BusinessName) ? table.BusinessName! : GenUtils.ToCamelCase(GenUtils.StripTablePrefix(table.TableName));
        var moduleName = !string.IsNullOrEmpty(table.ModuleName) ? table.ModuleName! : "system";
        var functionName = !string.IsNullOrEmpty(table.FunctionName) ? table.FunctionName! : (!string.IsNullOrEmpty(table.TableComment) ? table.TableComment : className);
        var pk = columns.FirstOrDefault(c => c.IsPk == "1") ?? columns.FirstOrDefault();
        return new Ctx
        {
            Table = table,
            Columns = columns,
            ClassName = className,
            EntityVar = className.Length == 0 ? className : char.ToLowerInvariant(className[0]) + className[1..],
            BusinessName = businessName,
            ModuleName = moduleName,
            FunctionName = functionName,
            RoutePath = $"{moduleName}/{businessName}",
            Perm = $"{moduleName}:{businessName}",
            Pk = pk!,
            PkField = pk != null ? (pk.JavaField ?? "id") : "id",
        };
    }

    private static string Safe(string? str) => (str ?? "").Replace("'", "").Replace("\n", " ");

    // 业务列：剔除主键与基类列
    private static List<GenTableColumn> BizColumns(List<GenTableColumn> columns) =>
        columns.Where(c => c.IsPk != "1" && !GenUtils.BaseColumns.Contains(c.ColumnName)).ToList();

    // ========== entity ==========
    public static string RenderEntity(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var lines = new List<string>
        {
            "import { Type } from 'class-transformer'",
            "import { IsNumber, IsOptional, IsString } from 'class-validator'",
            "import { BaseEntity } from 'src/common/base_entity'",
            "import { Column, Entity, PrimaryGeneratedColumn } from 'typeorm'",
            "",
            $"// {ctx.FunctionName}，对应表 {table.TableName}",
            $"@Entity({{ name: '{table.TableName}' }})",
            $"export class {ctx.ClassName} extends BaseEntity {{",
            $"  @PrimaryGeneratedColumn({{ name: '{ctx.Pk.ColumnName}', comment: '{(Safe(ctx.Pk.ColumnComment).Length > 0 ? Safe(ctx.Pk.ColumnComment) : "主键")}' }})",
            "  @Type()",
            "  @IsNumber()",
            $"  {ctx.PkField}: number",
        };
        foreach (var col in BizColumns(columns))
        {
            var tsType = GenUtils.JavaToTsType(col.JavaType);
            var optional = col.IsRequired != "1";
            var len = GenUtils.ParseColumnLength(col.ColumnType);
            var opts = $"name: '{col.ColumnName}', comment: '{Safe(col.ColumnComment)}'";
            if (tsType == "string" && len.HasValue) opts += $", length: {len.Value}";
            if (GenUtils.IsTextType(col.ColumnType)) opts += ", type: 'text', nullable: true";
            else if (tsType == "string") opts += ", default: ''";
            else if (tsType == "number") opts += ", default: 0";
            lines.Add("");
            lines.Add($"  /* {(string.IsNullOrEmpty(col.ColumnComment) ? col.ColumnName : col.ColumnComment)} */");
            lines.Add($"  @Column({{ {opts} }})");
            if (tsType == "number")
            {
                lines.Add("  @Type()");
                lines.Add("  @IsNumber()");
            }
            else
            {
                lines.Add("  @IsString()");
            }
            if (optional) lines.Add("  @IsOptional()");
            lines.Add($"  {col.JavaField}{(optional ? "?" : "")}: {tsType}");
        }
        lines.Add("}");
        lines.Add("");
        return string.Join("\n", lines);
    }

    // ========== dto ==========
    public static string RenderDto(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var lines = new List<string>
        {
            "import { ApiProperty, OmitType } from '@nestjs/swagger'",
            "import { Type } from 'class-transformer'",
            "import { IsNumber, IsOptional, IsString } from 'class-validator'",
            "import { PaginationDto } from 'src/common/base_dto'",
            $"import {{ {ctx.ClassName} }} from './entities/{ctx.BusinessName}.entity'",
            "",
            $"export class ReqAdd{ctx.ClassName}Dto extends OmitType({ctx.ClassName}, ['{ctx.PkField}'] as const) {{}}",
            "",
            $"export class ReqUpdate{ctx.ClassName}Dto extends ReqAdd{ctx.ClassName}Dto {{",
            $"  @ApiProperty({{ description: '{(Safe(ctx.Pk.ColumnComment).Length > 0 ? Safe(ctx.Pk.ColumnComment) : "主键")}' }})",
            "  @Type()",
            "  @IsNumber()",
            $"  {ctx.PkField}: number",
            "}",
            "",
            $"export class Req{ctx.ClassName}ListDto extends PaginationDto {{",
        };
        var queryCols = columns.Where(c => c.IsQuery == "1" && c.IsPk != "1").ToList();
        foreach (var col in queryCols)
        {
            var tsType = GenUtils.JavaToTsType(col.JavaType);
            lines.Add($"  @ApiProperty({{ description: '{Safe(col.ColumnComment)}', required: false }})");
            lines.Add("  @IsOptional()");
            if (tsType == "number")
            {
                lines.Add("  @Type()");
                lines.Add("  @IsNumber()");
            }
            else
            {
                lines.Add("  @IsString()");
            }
            lines.Add($"  {col.JavaField}?: {tsType}");
        }
        lines.Add("}");
        lines.Add("");
        return string.Join("\n", lines);
    }

    // ========== service ==========
    public static string RenderService(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var repo = $"{ctx.EntityVar}Repository";
        var lines = new List<string>
        {
            "import { Injectable } from '@nestjs/common'",
            "import { InjectRepository } from '@nestjs/typeorm'",
            "import { Between, FindOptionsWhere, In, Like, Repository } from 'typeorm'",
            "import { PaginatedDto } from 'src/common/base_dto'",
            "import { ApiException } from 'src/common/types'",
            $"import * as dtos from './{ctx.BusinessName}.dto'",
            $"import {{ {ctx.ClassName} }} from './entities/{ctx.BusinessName}.entity'",
            "",
            "@Injectable()",
            $"export class {ctx.ClassName}Service {{",
            $"  constructor(@InjectRepository({ctx.ClassName}) private readonly {repo}: Repository<{ctx.ClassName}>) {{}}",
            "",
            "  /* 分页查询 */",
            $"  async list(dto: dtos.Req{ctx.ClassName}ListDto): Promise<PaginatedDto<{ctx.ClassName}>> {{",
            $"    const where: FindOptionsWhere<{ctx.ClassName}> = {{}}",
        };
        foreach (var col in columns.Where(c => c.IsQuery == "1" && c.IsPk != "1"))
        {
            if (col.QueryType == "LIKE")
                lines.Add($"    if (dto.{col.JavaField}) where.{col.JavaField} = Like(`%${{dto.{col.JavaField}}}%`)");
            else
                lines.Add($"    if (dto.{col.JavaField} !== undefined && dto.{col.JavaField} !== '') where.{col.JavaField} = dto.{col.JavaField} as any");
        }
        lines.Add($"    const result = await this.{repo}.findAndCount({{ where, order: {{ {ctx.PkField}: 'DESC' }}, skip: dto.skip, take: dto.take }})");
        lines.Add("    return { rows: result[0], total: result[1] }");
        lines.Add("  }");
        lines.Add("");
        lines.Add($"  findById({ctx.PkField}: number) {{");
        lines.Add($"    return this.{repo}.findOneBy({{ {ctx.PkField} }})");
        lines.Add("  }");
        lines.Add("");
        lines.Add("  /* 新增 */");
        lines.Add($"  async add(dto: dtos.ReqAdd{ctx.ClassName}Dto) {{");
        lines.Add($"    const entity = Object.assign(new {ctx.ClassName}(), dto)");
        lines.Add("    entity.createTime = entity.updateTime = new Date()");
        lines.Add($"    await this.{repo}.save(entity)");
        lines.Add("  }");
        lines.Add("");
        lines.Add("  /* 编辑 */");
        lines.Add($"  async update(dto: dtos.ReqUpdate{ctx.ClassName}Dto) {{");
        lines.Add($"    const exist = await this.findById(dto.{ctx.PkField})");
        lines.Add($"    if (!exist) throw new ApiException('{ctx.FunctionName}不存在')");
        lines.Add($"    await this.{repo}.update({{ {ctx.PkField}: dto.{ctx.PkField} }}, {{ ...dto, updateTime: new Date() }})");
        lines.Add("  }");
        lines.Add("");
        lines.Add("  /* 批量删除 */");
        lines.Add("  async delete(ids: number[]) {");
        lines.Add($"    await this.{repo}.delete({{ {ctx.PkField}: In(ids) }})");
        lines.Add("  }");
        lines.Add("}");
        lines.Add("");
        return string.Join("\n", lines);
    }

    // ========== controller ==========
    public static string RenderController(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var svc = $"{ctx.EntityVar}Service";
        var lines = new List<string>
        {
            "import { Body, Controller, Delete, Get, Param, Post, Put, Query } from '@nestjs/common'",
            "import { ApiTags } from '@nestjs/swagger'",
            "import * as decorators from 'src/common/decorators'",
            "import { DataObj } from 'src/common/types'",
            "import { PaginationPipe } from 'src/common/pipes'",
            $"import * as dtos from './{ctx.BusinessName}.dto'",
            $"import {{ {ctx.ClassName}Service }} from './{ctx.BusinessName}.service'",
            $"import {{ {ctx.ClassName} }} from './entities/{ctx.BusinessName}.entity'",
            "",
            $"@ApiTags('{ctx.FunctionName}管理')",
            $"@Controller('{ctx.RoutePath}')",
            $"export class {ctx.ClassName}Controller {{",
            $"  constructor(private readonly {svc}: {ctx.ClassName}Service) {{}}",
            "",
            "  /* 分页查询 */",
            "  @Get('list')",
            $"  @decorators.RequiresPermissions('{ctx.Perm}:query')",
            $"  @decorators.ApiPaginatedResponse({ctx.ClassName})",
            $"  async list(@Query(PaginationPipe) dto: dtos.Req{ctx.ClassName}ListDto) {{",
            $"    return this.{svc}.list(dto)",
            "  }",
            "",
            "  /* 详情 */",
            $"  @Get(':{ctx.PkField}')",
            $"  @decorators.RequiresPermissions('{ctx.Perm}:query')",
            $"  @decorators.ApiDataResponse(decorators.typeEnum.object, {ctx.ClassName})",
            $"  async one(@Param('{ctx.PkField}') {ctx.PkField}: number) {{",
            $"    return DataObj.create(await this.{svc}.findById({ctx.PkField}))",
            "  }",
            "",
            "  /* 新增 */",
            "  @decorators.RepeatSubmit()",
            "  @Post()",
            $"  @decorators.RequiresPermissions('{ctx.Perm}:add')",
            $"  @decorators.Log({{ title: '{ctx.FunctionName}', businessType: decorators.BusinessTypeEnum.insert }})",
            $"  async add(@Body() dto: dtos.ReqAdd{ctx.ClassName}Dto) {{",
            $"    await this.{svc}.add(dto)",
            "  }",
            "",
            "  /* 修改 */",
            "  @decorators.RepeatSubmit()",
            "  @Put()",
            $"  @decorators.RequiresPermissions('{ctx.Perm}:edit')",
            $"  @decorators.Log({{ title: '{ctx.FunctionName}', businessType: decorators.BusinessTypeEnum.update }})",
            $"  async update(@Body() dto: dtos.ReqUpdate{ctx.ClassName}Dto) {{",
            $"    await this.{svc}.update(dto)",
            "  }",
            "",
            "  /* 删除 */",
            "  @Delete(':ids')",
            $"  @decorators.RequiresPermissions('{ctx.Perm}:remove')",
            $"  @decorators.Log({{ title: '{ctx.FunctionName}', businessType: decorators.BusinessTypeEnum.delete }})",
            "  async delete(@Param('ids') ids: string) {",
            $"    await this.{svc}.delete(ids.split(',').map(Number))",
            "  }",
            "}",
            "",
        };
        return string.Join("\n", lines);
    }

    // ========== module ==========
    public static string RenderModule(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var lines = new List<string>
        {
            "import { Module } from '@nestjs/common'",
            "import { TypeOrmModule } from '@nestjs/typeorm'",
            $"import {{ {ctx.ClassName}Service }} from './{ctx.BusinessName}.service'",
            $"import {{ {ctx.ClassName}Controller }} from './{ctx.BusinessName}.controller'",
            $"import {{ {ctx.ClassName} }} from './entities/{ctx.BusinessName}.entity'",
            "",
            "@Module({",
            $"  imports: [TypeOrmModule.forFeature([{ctx.ClassName}])],",
            $"  controllers: [{ctx.ClassName}Controller],",
            $"  providers: [{ctx.ClassName}Service],",
            $"  exports: [{ctx.ClassName}Service],",
            "})",
            $"export class {ctx.ClassName}Module {{}}",
            "",
        };
        return string.Join("\n", lines);
    }

    // ========== 前端 api（llysc 风格，就地 http_api.js）==========
    public static string RenderApi(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var c = ctx.ClassName;
        var p = ctx.RoutePath;
        var lines = new List<string>
        {
            "import request from '@/libs/request'",
            "",
            $"// {ctx.FunctionName}",
            $"export const list{c} = (params) => request({{ url: '/{p}/list', method: 'GET', params }})",
            "export const get" + c + " = (id) => request({ url: `/" + p + "/${id}`, method: 'GET' })",
            $"export const add{c} = (data) => request({{ url: '/{p}', method: 'POST', data }})",
            $"export const update{c} = (data) => request({{ url: '/{p}', method: 'PUT', data }})",
            "export const del" + c + " = (ids) => request({ url: `/" + p + "/${ids}`, method: 'DELETE' })",
            "",
        };
        return string.Join("\n", lines);
    }

    // ========== 前端 Vue 页面（Element Plus + script setup）==========
    public static string RenderVue(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var c = ctx.ClassName;
        var queryCols = columns.Where(col => col.IsQuery == "1" && col.IsPk != "1").ToList();
        var listCols = columns.Where(col => col.IsList == "1" && col.IsPk != "1").ToList();
        var formCols = columns.Where(col => (col.IsInsert == "1" || col.IsEdit == "1") && col.IsPk != "1").ToList();
        var l = new List<string>
        {
            "<template>",
            "  <div class=\"app-container\">",
            "    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\" v-show=\"showSearch\">",
        };
        foreach (var col in queryCols)
        {
            l.Add($"      <el-form-item label=\"{Safe(col.ColumnComment)}\" prop=\"{col.JavaField}\">");
            l.Add($"        <el-input v-model=\"queryParams.{col.JavaField}\" placeholder=\"请输入{Safe(col.ColumnComment)}\" clearable @keyup.enter=\"handleQuery\" />");
            l.Add("      </el-form-item>");
        }
        l.Add("      <el-form-item>");
        l.Add("        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>");
        l.Add("        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>");
        l.Add("      </el-form-item>");
        l.Add("    </el-form>");
        l.Add("    <el-row :gutter=\"10\" class=\"mb8\">");
        l.Add($"      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['{ctx.Perm}:add']\">新增</el-button></el-col>");
        l.Add($"      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['{ctx.Perm}:remove']\">删除</el-button></el-col>");
        l.Add("    </el-row>");
        l.Add("    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">");
        l.Add("      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />");
        foreach (var col in listCols)
            l.Add($"      <el-table-column label=\"{Safe(col.ColumnComment)}\" align=\"center\" prop=\"{col.JavaField}\" />");
        l.Add("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">");
        l.Add("        <template #default=\"scope\">");
        l.Add($"          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['{ctx.Perm}:edit']\">修改</el-button>");
        l.Add($"          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['{ctx.Perm}:remove']\">删除</el-button>");
        l.Add("        </template>");
        l.Add("      </el-table-column>");
        l.Add("    </el-table>");
        l.Add("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />");
        l.Add("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>");
        l.Add("      <el-form ref=\"formRef\" :model=\"form\" :rules=\"rules\" label-width=\"100px\">");
        foreach (var col in formCols)
        {
            l.Add($"        <el-form-item label=\"{Safe(col.ColumnComment)}\" prop=\"{col.JavaField}\">");
            if (col.HtmlType == "textarea")
                l.Add($"          <el-input v-model=\"form.{col.JavaField}\" type=\"textarea\" placeholder=\"请输入{Safe(col.ColumnComment)}\" />");
            else
                l.Add($"          <el-input v-model=\"form.{col.JavaField}\" placeholder=\"请输入{Safe(col.ColumnComment)}\" />");
            l.Add("        </el-form-item>");
        }
        l.Add("      </el-form>");
        l.Add("      <template #footer>");
        l.Add("        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>");
        l.Add("        <el-button @click=\"cancel\">取 消</el-button>");
        l.Add("      </template>");
        l.Add("    </el-dialog>");
        l.Add("  </div>");
        l.Add("</template>");
        l.Add("");
        l.Add("<script setup>");
        l.Add($"import {{ list{c}, get{c}, add{c}, update{c}, del{c} }} from './http_api'");
        l.Add("");
        l.Add("const { proxy } = getCurrentInstance()");
        l.Add("const list = ref([])");
        l.Add("const open = ref(false)");
        l.Add("const loading = ref(true)");
        l.Add("const showSearch = ref(true)");
        l.Add("const ids = ref([])");
        l.Add("const total = ref(0)");
        l.Add("const title = ref('')");
        var qInit = string.Join(", ", queryCols.Select(col => $"{col.JavaField}: undefined"));
        l.Add($"const queryParams = ref({{ pageNum: 1, pageSize: 10{(qInit.Length > 0 ? ", " + qInit : "")} }})");
        l.Add("const form = ref({})");
        l.Add("const formRef = ref()");
        l.Add("const queryRef = ref()");
        l.Add("const rules = {}");
        l.Add("");
        l.Add("function getList() {");
        l.Add("  loading.value = true");
        l.Add($"  list{c}(queryParams.value).then((response) => {{");
        l.Add("    list.value = response.rows");
        l.Add("    total.value = response.total");
        l.Add("    loading.value = false");
        l.Add("  })");
        l.Add("}");
        l.Add("function handleQuery() { queryParams.value.pageNum = 1; getList() }");
        l.Add("function resetQuery() { proxy.resetForm(\"queryRef\"); handleQuery() }");
        l.Add("function handleSelectionChange(selection) { ids.value = selection.map((item) => item." + ctx.PkField + ") }");
        l.Add("function reset() { form.value = {}; proxy.resetForm(\"formRef\") }");
        l.Add("function cancel() { open.value = false; reset() }");
        l.Add("function handleAdd() { reset(); open.value = true; title.value = \"新增" + ctx.FunctionName + "\" }");
        l.Add("function handleUpdate(row) {");
        l.Add("  reset()");
        l.Add($"  get{c}(row.{ctx.PkField}).then((response) => {{ form.value = response.data; open.value = true; title.value = \"修改{ctx.FunctionName}\" }})");
        l.Add("}");
        l.Add("function submitForm() {");
        l.Add("  formRef.value.validate((valid) => {");
        l.Add("    if (!valid) return");
        l.Add($"    const action = form.value.{ctx.PkField} ? update{c} : add{c}");
        l.Add("    action(form.value).then(() => {");
        l.Add("      proxy.$modal.msgSuccess(form.value." + ctx.PkField + " ? \"修改成功\" : \"新增成功\")");
        l.Add("      open.value = false");
        l.Add("      getList()");
        l.Add("    })");
        l.Add("  })");
        l.Add("}");
        l.Add("function handleDelete(row) {");
        l.Add($"  const delIds = row ? [row.{ctx.PkField}] : ids.value");
        l.Add("  proxy.$modal.confirm(\"确认删除选中的" + ctx.FunctionName + "？\").then(() => {");
        l.Add($"    return del{c}(delIds.join(\",\"))");
        l.Add("  }).then(() => { getList(); proxy.$modal.msgSuccess(\"删除成功\") }).catch(() => {})");
        l.Add("}");
        l.Add("");
        l.Add("getList()");
        l.Add("</script>");
        l.Add("");
        return string.Join("\n", l);
    }

    // ========== 菜单 SQL ==========
    public static string RenderSql(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var parent = table.ParentMenuId ?? 0;
        var l = new List<string>
        {
            $"-- {ctx.FunctionName} 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）",
            "-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面",
            "INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)",
            $"VALUES ('{ctx.FunctionName}', {parent}, 1, '{ctx.BusinessName}', '{ctx.ModuleName}/{ctx.BusinessName}/index', 'C', '{ctx.Perm}:list', '#');",
            "-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id",
            "-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES",
            $"--   ('{ctx.FunctionName}查询', @menuId, 1, 'F', '{ctx.Perm}:query'),",
            $"--   ('{ctx.FunctionName}新增', @menuId, 2, 'F', '{ctx.Perm}:add'),",
            $"--   ('{ctx.FunctionName}修改', @menuId, 3, 'F', '{ctx.Perm}:edit'),",
            $"--   ('{ctx.FunctionName}删除', @menuId, 4, 'F', '{ctx.Perm}:remove');",
            "",
        };
        return string.Join("\n", l);
    }

    // 生成全部产物：返回 { 相对路径: 源码 }（用 List 保序，对齐 NestJS 对象插入序）
    public static List<KeyValuePair<string, string>> RenderAll(GenTable table, List<GenTableColumn> columns)
    {
        var ctx = BuildCtx(table, columns);
        var b = $"{ctx.ModuleName}/{ctx.BusinessName}";
        return new List<KeyValuePair<string, string>>
        {
            new($"server/{b}/entities/{ctx.BusinessName}.entity.ts", RenderEntity(table, columns)),
            new($"server/{b}/{ctx.BusinessName}.dto.ts", RenderDto(table, columns)),
            new($"server/{b}/{ctx.BusinessName}.service.ts", RenderService(table, columns)),
            new($"server/{b}/{ctx.BusinessName}.controller.ts", RenderController(table, columns)),
            new($"server/{b}/{ctx.BusinessName}.module.ts", RenderModule(table, columns)),
            new($"ui/views/{b}/index.vue", RenderVue(table, columns)),
            new($"ui/views/{b}/http_api.js", RenderApi(table, columns)),
            new($"sql/{ctx.BusinessName}_menu.sql", RenderSql(table, columns)),
        };
    }
}
