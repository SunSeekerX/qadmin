// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串
// 产物面向 qadmin 技术栈：NestJS(entity/dto/service/controller/module) + Vue3/ElementPlus + llysc 风格 api + 菜单 SQL
import { GenTable, GenTableColumn } from './gen.entities'
import * as gu from './gen_utils'

interface Ctx {
  table: GenTable
  columns: GenTableColumn[]
  className: string
  entityVar: string
  businessName: string
  moduleName: string
  functionName: string
  routePath: string
  perm: string
  pk: GenTableColumn
  pkField: string
}

const buildCtx = (table: GenTable, columns: GenTableColumn[]): Ctx => {
  const className = table.className || gu.toPascalCase(gu.stripTablePrefix(table.tableName))
  const businessName = table.businessName || gu.toCamelCase(gu.stripTablePrefix(table.tableName))
  const moduleName = table.moduleName || 'system'
  const functionName = table.functionName || table.tableComment || className
  const pk = columns.find((c) => c.isPk === '1') || columns[0]
  return {
    table,
    columns,
    className,
    entityVar: className.charAt(0).toLowerCase() + className.slice(1),
    businessName,
    moduleName,
    functionName,
    routePath: `${moduleName}/${businessName}`,
    perm: `${moduleName}:${businessName}`,
    pk,
    pkField: pk ? pk.javaField : 'id',
  }
}

const safe = (str: string): string => (str || '').replace(/'/g, '').replace(/\n/g, ' ')

// 业务列：剔除主键与基类列
const bizColumns = (columns: GenTableColumn[]): GenTableColumn[] =>
  columns.filter((c) => c.isPk !== '1' && !gu.BASE_COLUMNS.has(c.columnName))

// ========== entity ==========
export const renderEntity = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const lines: string[] = []
  lines.push("import { Type } from 'class-transformer'")
  lines.push("import { IsNumber, IsOptional, IsString } from 'class-validator'")
  lines.push("import { BaseEntity } from 'src/common/base_entity'")
  lines.push("import { Column, Entity, PrimaryGeneratedColumn } from 'typeorm'")
  lines.push('')
  lines.push(`// ${ctx.functionName}，对应表 ${table.tableName}`)
  lines.push(`@Entity({ name: '${table.tableName}' })`)
  lines.push(`export class ${ctx.className} extends BaseEntity {`)
  // 主键
  lines.push(`  @PrimaryGeneratedColumn({ name: '${ctx.pk.columnName}', comment: '${safe(ctx.pk.columnComment) || '主键'}' }) @Type() @IsNumber() ${ctx.pkField}: number`)
  // 业务列
  for (const col of bizColumns(columns)) {
    const tsType = gu.javaToTsType(col.javaType)
    const optional = col.isRequired !== '1'
    const len = gu.parseColumnLength(col.columnType)
    let opts = `name: '${col.columnName}', comment: '${safe(col.columnComment)}'`
    if (tsType === 'string' && len) opts += `, length: ${len}`
    if (gu.isTextType(col.columnType)) opts += `, type: 'text', nullable: true`
    else if (tsType === 'string') opts += ", default: ''"
    else if (tsType === 'number') opts += ', default: 0'
    lines.push(`  @Column({ ${opts} }) ${tsType === 'number' ? '@Type() @IsNumber()' : '@IsString()'}${optional ? ' @IsOptional()' : ''} ${col.javaField}${optional ? '?' : ''}: ${tsType}`)
  }
  lines.push('}')
  lines.push('')
  return lines.join('\n')
}

// ========== dto ==========
export const renderDto = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const lines: string[] = []
  lines.push("import { ApiProperty, OmitType } from '@nestjs/swagger'")
  lines.push("import { Type } from 'class-transformer'")
  lines.push("import { IsNumber, IsOptional, IsString } from 'class-validator'")
  lines.push("import { PaginationDto } from 'src/common/base_dto'")
  lines.push(`import { ${ctx.className} } from './${ctx.businessName}.entities'`)
  lines.push('')
  lines.push(`export class ReqAdd${ctx.className}Dto extends OmitType(${ctx.className}, ['${ctx.pkField}'] as const) {}`)
  lines.push('')
  lines.push(`export class ReqUpdate${ctx.className}Dto extends ReqAdd${ctx.className}Dto {`)
  lines.push(`  @ApiProperty({ description: '${safe(ctx.pk.columnComment) || '主键'}' }) @Type() @IsNumber() ${ctx.pkField}: number`)
  lines.push('}')
  lines.push('')
  lines.push(`export class Req${ctx.className}ListDto extends PaginationDto {`)
  const queryCols = columns.filter((c) => c.isQuery === '1' && c.isPk !== '1')
  for (const col of queryCols) {
    const tsType = gu.javaToTsType(col.javaType)
    lines.push(`  @ApiProperty({ description: '${safe(col.columnComment)}', required: false }) @IsOptional() ${tsType === 'number' ? '@Type() @IsNumber()' : '@IsString()'} ${col.javaField}?: ${tsType}`)
  }
  lines.push('}')
  lines.push('')
  return lines.join('\n')
}

// ========== service ==========
export const renderService = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const repo = `${ctx.entityVar}Repository`
  const lines: string[] = []
  lines.push("import { Injectable } from '@nestjs/common'")
  lines.push("import { InjectRepository } from '@nestjs/typeorm'")
  lines.push("import { Between, FindOptionsWhere, In, Like, Repository } from 'typeorm'")
  lines.push("import { PaginatedDto } from 'src/common/base_dto'")
  lines.push("import { ApiException } from 'src/common/types'")
  lines.push(`import * as dtos from './${ctx.businessName}.dto'`)
  lines.push(`import { ${ctx.className} } from './${ctx.businessName}.entities'`)
  lines.push('')
  lines.push('@Injectable()')
  lines.push(`export class ${ctx.className}Service {`)
  lines.push(`  constructor(@InjectRepository(${ctx.className}) private readonly ${repo}: Repository<${ctx.className}>) {}`)
  lines.push('')
  lines.push(`  /* 分页查询 */`)
  lines.push(`  async list(dto: dtos.Req${ctx.className}ListDto): Promise<PaginatedDto<${ctx.className}>> {`)
  lines.push(`    const where: FindOptionsWhere<${ctx.className}> = {}`)
  for (const col of columns.filter((c) => c.isQuery === '1' && c.isPk !== '1')) {
    if (col.queryType === 'LIKE') {
      lines.push(`    if (dto.${col.javaField}) where.${col.javaField} = Like(\`%\${dto.${col.javaField}}%\`)`)
    } else {
      lines.push(`    if (dto.${col.javaField} !== undefined && dto.${col.javaField} !== '') where.${col.javaField} = dto.${col.javaField} as any`)
    }
  }
  lines.push(`    const result = await this.${repo}.findAndCount({ where, order: { ${ctx.pkField}: 'DESC' }, skip: dto.skip, take: dto.take })`)
  lines.push('    return { rows: result[0], total: result[1] }')
  lines.push('  }')
  lines.push('')
  lines.push(`  findById(${ctx.pkField}: number) {`)
  lines.push(`    return this.${repo}.findOneBy({ ${ctx.pkField} })`)
  lines.push('  }')
  lines.push('')
  lines.push(`  /* 新增 */`)
  lines.push(`  async add(dto: dtos.ReqAdd${ctx.className}Dto) {`)
  lines.push(`    const entity = Object.assign(new ${ctx.className}(), dto)`)
  lines.push('    entity.createTime = entity.updateTime = new Date()')
  lines.push(`    await this.${repo}.save(entity)`)
  lines.push('  }')
  lines.push('')
  lines.push(`  /* 编辑 */`)
  lines.push(`  async update(dto: dtos.ReqUpdate${ctx.className}Dto) {`)
  lines.push(`    const exist = await this.findById(dto.${ctx.pkField})`)
  lines.push(`    if (!exist) throw new ApiException('${ctx.functionName}不存在')`)
  lines.push(`    await this.${repo}.update({ ${ctx.pkField}: dto.${ctx.pkField} }, { ...dto, updateTime: new Date() })`)
  lines.push('  }')
  lines.push('')
  lines.push(`  /* 批量删除 */`)
  lines.push('  async delete(ids: number[]) {')
  lines.push(`    await this.${repo}.delete({ ${ctx.pkField}: In(ids) })`)
  lines.push('  }')
  lines.push('}')
  lines.push('')
  return lines.join('\n')
}

// ========== controller ==========
export const renderController = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const svc = `${ctx.entityVar}Service`
  const lines: string[] = []
  lines.push("import { Body, Controller, Delete, Get, Param, Post, Put, Query } from '@nestjs/common'")
  lines.push("import { ApiTags } from '@nestjs/swagger'")
  lines.push("import * as decorators from 'src/common/decorators'")
  lines.push("import { PaginationPipe } from 'src/common/pipes'")
  lines.push(`import * as dtos from './${ctx.businessName}.dto'`)
  lines.push(`import { ${ctx.className}Service } from './${ctx.businessName}.service'`)
  lines.push(`import { ${ctx.className} } from './${ctx.businessName}.entities'`)
  lines.push('')
  lines.push(`@ApiTags('${ctx.functionName}管理')`)
  lines.push(`@Controller('${ctx.routePath}')`)
  lines.push(`export class ${ctx.className}Controller {`)
  lines.push(`  constructor(private readonly ${svc}: ${ctx.className}Service) {}`)
  lines.push('')
  lines.push('  /* 分页查询 */')
  lines.push("  @Get('list')")
  lines.push(`  @decorators.RequiresPermissions('${ctx.perm}:query')`)
  lines.push(`  @decorators.ApiPaginatedResponse(${ctx.className})`)
  lines.push(`  async list(@Query(PaginationPipe) dto: dtos.Req${ctx.className}ListDto) {`)
  lines.push(`    return this.${svc}.list(dto)`)
  lines.push('  }')
  lines.push('')
  lines.push('  /* 详情 */')
  lines.push(`  @Get(':${ctx.pkField}')`)
  lines.push(`  @decorators.RequiresPermissions('${ctx.perm}:query')`)
  lines.push(`  @decorators.ApiDataResponse(decorators.typeEnum.object, ${ctx.className})`)
  lines.push(`  async one(@Param('${ctx.pkField}') ${ctx.pkField}: number) {`)
  lines.push(`    return this.${svc}.findById(${ctx.pkField})`)
  lines.push('  }')
  lines.push('')
  lines.push('  /* 新增 */')
  lines.push('  @decorators.RepeatSubmit()')
  lines.push('  @Post()')
  lines.push(`  @decorators.RequiresPermissions('${ctx.perm}:add')`)
  lines.push(`  @decorators.Log({ title: '${ctx.functionName}', businessType: decorators.BusinessTypeEnum.insert })`)
  lines.push(`  async add(@Body() dto: dtos.ReqAdd${ctx.className}Dto) {`)
  lines.push(`    await this.${svc}.add(dto)`)
  lines.push('  }')
  lines.push('')
  lines.push('  /* 修改 */')
  lines.push('  @decorators.RepeatSubmit()')
  lines.push('  @Put()')
  lines.push(`  @decorators.RequiresPermissions('${ctx.perm}:edit')`)
  lines.push(`  @decorators.Log({ title: '${ctx.functionName}', businessType: decorators.BusinessTypeEnum.update })`)
  lines.push(`  async update(@Body() dto: dtos.ReqUpdate${ctx.className}Dto) {`)
  lines.push(`    await this.${svc}.update(dto)`)
  lines.push('  }')
  lines.push('')
  lines.push('  /* 删除 */')
  lines.push("  @Delete(':ids')")
  lines.push(`  @decorators.RequiresPermissions('${ctx.perm}:remove')`)
  lines.push(`  @decorators.Log({ title: '${ctx.functionName}', businessType: decorators.BusinessTypeEnum.delete })`)
  lines.push("  async delete(@Param('ids') ids: string) {")
  lines.push(`    await this.${svc}.delete(ids.split(',').map(Number))`)
  lines.push('  }')
  lines.push('}')
  lines.push('')
  return lines.join('\n')
}

// ========== module ==========
export const renderModule = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const lines: string[] = []
  lines.push("import { Module } from '@nestjs/common'")
  lines.push("import { TypeOrmModule } from '@nestjs/typeorm'")
  lines.push(`import { ${ctx.className}Service } from './${ctx.businessName}.service'`)
  lines.push(`import { ${ctx.className}Controller } from './${ctx.businessName}.controller'`)
  lines.push(`import { ${ctx.className} } from './${ctx.businessName}.entities'`)
  lines.push('')
  lines.push('@Module({')
  lines.push(`  imports: [TypeOrmModule.forFeature([${ctx.className}])],`)
  lines.push(`  controllers: [${ctx.className}Controller],`)
  lines.push(`  providers: [${ctx.className}Service],`)
  lines.push(`  exports: [${ctx.className}Service],`)
  lines.push('})')
  lines.push(`export class ${ctx.className}Module {}`)
  lines.push('')
  return lines.join('\n')
}

// ========== 前端 api（llysc 风格，就地 http_api.js）==========
export const renderApi = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const C = ctx.className
  const p = ctx.routePath
  const lines: string[] = []
  lines.push("import request from '@/libs/request'")
  lines.push('')
  lines.push(`// ${ctx.functionName}`)
  lines.push(`export const list${C} = (params) => request({ url: '/${p}/list', method: 'GET', params })`)
  lines.push("export const get" + C + " = (id) => request({ url: `/" + p + "/${id}`, method: 'GET' })")
  lines.push(`export const add${C} = (data) => request({ url: '/${p}', method: 'POST', data })`)
  lines.push(`export const update${C} = (data) => request({ url: '/${p}', method: 'PUT', data })`)
  lines.push("export const del" + C + " = (ids) => request({ url: `/" + p + "/${ids}`, method: 'DELETE' })")
  lines.push('')
  return lines.join('\n')
}

// ========== 前端 Vue 页面（Element Plus + script setup）==========
export const renderVue = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const C = ctx.className
  const queryCols = columns.filter((c) => c.isQuery === '1' && c.isPk !== '1')
  const listCols = columns.filter((c) => c.isList === '1' && c.isPk !== '1')
  const formCols = columns.filter((c) => (c.isInsert === '1' || c.isEdit === '1') && c.isPk !== '1')
  const L: string[] = []
  L.push('<template>')
  L.push('  <div class="app-container">')
  // 搜索
  L.push('    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">')
  for (const col of queryCols) {
    L.push(`      <el-form-item label="${safe(col.columnComment)}" prop="${col.javaField}">`)
    L.push(`        <el-input v-model="queryParams.${col.javaField}" placeholder="请输入${safe(col.columnComment)}" clearable @keyup.enter="handleQuery" />`)
    L.push('      </el-form-item>')
  }
  L.push('      <el-form-item>')
  L.push('        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>')
  L.push('        <el-button icon="Refresh" @click="resetQuery">重置</el-button>')
  L.push('      </el-form-item>')
  L.push('    </el-form>')
  // 操作栏
  L.push('    <el-row :gutter="10" class="mb8">')
  L.push(`      <el-col :span="1.5"><el-button type="primary" plain icon="Plus" @click="handleAdd" v-hasPermi="['${ctx.perm}:add']">新增</el-button></el-col>`)
  L.push(`      <el-col :span="1.5"><el-button type="danger" plain icon="Delete" :disabled="!ids.length" @click="handleDelete()" v-hasPermi="['${ctx.perm}:remove']">删除</el-button></el-col>`)
  L.push('    </el-row>')
  // 表格
  L.push('    <el-table v-loading="loading" :data="list" @selection-change="handleSelectionChange">')
  L.push('      <el-table-column type="selection" width="55" align="center" />')
  for (const col of listCols) {
    L.push(`      <el-table-column label="${safe(col.columnComment)}" align="center" prop="${col.javaField}" />`)
  }
  L.push('      <el-table-column label="操作" align="center" width="160">')
  L.push('        <template #default="scope">')
  L.push(`          <el-button link type="primary" icon="Edit" @click="handleUpdate(scope.row)" v-hasPermi="['${ctx.perm}:edit']">修改</el-button>`)
  L.push(`          <el-button link type="primary" icon="Delete" @click="handleDelete(scope.row)" v-hasPermi="['${ctx.perm}:remove']">删除</el-button>`)
  L.push('        </template>')
  L.push('      </el-table-column>')
  L.push('    </el-table>')
  L.push('    <pagination v-show="total > 0" :total="total" v-model:page="queryParams.pageNum" v-model:limit="queryParams.pageSize" @pagination="getList" />')
  // 弹窗
  L.push('    <el-dialog :title="title" v-model="open" width="500px" append-to-body>')
  L.push('      <el-form ref="formRef" :model="form" :rules="rules" label-width="100px">')
  for (const col of formCols) {
    L.push(`        <el-form-item label="${safe(col.columnComment)}" prop="${col.javaField}">`)
    if (col.htmlType === 'textarea') {
      L.push(`          <el-input v-model="form.${col.javaField}" type="textarea" placeholder="请输入${safe(col.columnComment)}" />`)
    } else {
      L.push(`          <el-input v-model="form.${col.javaField}" placeholder="请输入${safe(col.columnComment)}" />`)
    }
    L.push('        </el-form-item>')
  }
  L.push('      </el-form>')
  L.push('      <template #footer>')
  L.push('        <el-button type="primary" @click="submitForm">确 定</el-button>')
  L.push('        <el-button @click="cancel">取 消</el-button>')
  L.push('      </template>')
  L.push('    </el-dialog>')
  L.push('  </div>')
  L.push('</template>')
  L.push('')
  // script
  L.push('<script setup>')
  L.push(`import { list${C}, get${C}, add${C}, update${C}, del${C} } from './http_api'`)
  L.push('')
  L.push("const { proxy } = getCurrentInstance()")
  L.push('const list = ref([])')
  L.push('const open = ref(false)')
  L.push('const loading = ref(true)')
  L.push('const showSearch = ref(true)')
  L.push('const ids = ref([])')
  L.push('const total = ref(0)')
  L.push("const title = ref('')")
  const qInit = queryCols.map((c) => `${c.javaField}: undefined`).join(', ')
  L.push(`const queryParams = ref({ pageNum: 1, pageSize: 10${qInit ? ', ' + qInit : ''} })`)
  L.push('const form = ref({})')
  L.push('const formRef = ref()')
  L.push('const queryRef = ref()')
  L.push('const rules = {}')
  L.push('')
  L.push('function getList() {')
  L.push('  loading.value = true')
  L.push(`  list${C}(queryParams.value).then((response) => {`)
  L.push('    list.value = response.data.rows')
  L.push('    total.value = response.data.total')
  L.push('    loading.value = false')
  L.push('  })')
  L.push('}')
  L.push('function handleQuery() { queryParams.value.pageNum = 1; getList() }')
  L.push('function resetQuery() { proxy.resetForm("queryRef"); handleQuery() }')
  L.push('function handleSelectionChange(selection) { ids.value = selection.map((item) => item.' + ctx.pkField + ') }')
  L.push('function reset() { form.value = {}; proxy.resetForm("formRef") }')
  L.push('function cancel() { open.value = false; reset() }')
  L.push('function handleAdd() { reset(); open.value = true; title.value = "新增' + ctx.functionName + '" }')
  L.push('function handleUpdate(row) {')
  L.push(`  reset()`)
  L.push(`  get${C}(row.${ctx.pkField}).then((response) => { form.value = response.data; open.value = true; title.value = "修改${ctx.functionName}" })`)
  L.push('}')
  L.push('function submitForm() {')
  L.push('  formRef.value.validate((valid) => {')
  L.push('    if (!valid) return')
  L.push(`    const action = form.value.${ctx.pkField} ? update${C} : add${C}`)
  L.push('    action(form.value).then(() => {')
  L.push('      proxy.$modal.msgSuccess(form.value.' + ctx.pkField + ' ? "修改成功" : "新增成功")')
  L.push('      open.value = false')
  L.push('      getList()')
  L.push('    })')
  L.push('  })')
  L.push('}')
  L.push('function handleDelete(row) {')
  L.push(`  const delIds = row ? [row.${ctx.pkField}] : ids.value`)
  L.push('  proxy.$modal.confirm("确认删除选中的' + ctx.functionName + '？").then(() => {')
  L.push(`    return del${C}(delIds.join(","))`)
  L.push('  }).then(() => { getList(); proxy.$modal.msgSuccess("删除成功") }).catch(() => {})')
  L.push('}')
  L.push('')
  L.push('getList()')
  L.push('</script>')
  L.push('')
  return L.join('\n')
}

// ========== 菜单 SQL ==========
export const renderSql = (table: GenTable, columns: GenTableColumn[]): string => {
  const ctx = buildCtx(table, columns)
  const parent = table.parentMenuId || 0
  const L: string[] = []
  L.push(`-- ${ctx.functionName} 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）`)
  L.push("-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面")
  L.push(`INSERT INTO \`menu\` (\`menu_name\`, \`parentMenuId\`, \`order_num\`, \`path\`, \`component\`, \`menu_type\`, \`perms\`, \`icon\`)`)
  L.push(`VALUES ('${ctx.functionName}', ${parent}, 1, '${ctx.businessName}', '${ctx.moduleName}/${ctx.businessName}/index', 'C', '${ctx.perm}:list', '#');`)
  L.push('-- 按钮权限(F)：parentMenuId 改成上面新建菜单的 menu_id')
  L.push(`-- INSERT INTO \`menu\` (\`menu_name\`,\`parentMenuId\`,\`order_num\`,\`menu_type\`,\`perms\`) VALUES`)
  L.push(`--   ('${ctx.functionName}查询', @menuId, 1, 'F', '${ctx.perm}:query'),`)
  L.push(`--   ('${ctx.functionName}新增', @menuId, 2, 'F', '${ctx.perm}:add'),`)
  L.push(`--   ('${ctx.functionName}修改', @menuId, 3, 'F', '${ctx.perm}:edit'),`)
  L.push(`--   ('${ctx.functionName}删除', @menuId, 4, 'F', '${ctx.perm}:remove');`)
  L.push('')
  return L.join('\n')
}

// 生成全部产物：返回 { 相对路径: 源码 }
export const renderAll = (table: GenTable, columns: GenTableColumn[]): Record<string, string> => {
  const ctx = buildCtx(table, columns)
  const base = `${ctx.moduleName}/${ctx.businessName}`
  return {
    [`server/${base}/${ctx.businessName}.entities.ts`]: renderEntity(table, columns),
    [`server/${base}/${ctx.businessName}.dto.ts`]: renderDto(table, columns),
    [`server/${base}/${ctx.businessName}.service.ts`]: renderService(table, columns),
    [`server/${base}/${ctx.businessName}.controller.ts`]: renderController(table, columns),
    [`server/${base}/${ctx.businessName}.module.ts`]: renderModule(table, columns),
    [`ui/views/${base}/index.vue`]: renderVue(table, columns),
    [`ui/views/${base}/http_api.js`]: renderApi(table, columns),
    [`sql/${ctx.businessName}_menu.sql`]: renderSql(table, columns),
  }
}
