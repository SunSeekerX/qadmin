package com.qadmin.modules.tool.gen;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.stream.Collectors;

import com.qadmin.modules.tool.gen.entity.GenTable;
import com.qadmin.modules.tool.gen.entity.GenTableColumn;

// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串（对齐 NestJS gen_templates.ts）
// 产物面向 qadmin 技术栈：Java(Spring Boot + MyBatis-Plus 五件套) + Vue3/ElementPlus + 前端 api + 菜单 SQL
public final class GenTemplates {

  private GenTemplates() {}

  // 渲染上下文：从 GenTable + 列推导出的命名/权限/主键信息
  private static final class Ctx {
    GenTable table;
    List<GenTableColumn> columns;
    String className;
    String entityVar;
    String businessName;
    String moduleName;
    String functionName;
    String routePath;
    String perm;
    String javaPackage;
    GenTableColumn pk;
    String pkField;
    String pkJavaType;
  }

  // 构建渲染上下文
  private static Ctx buildCtx(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = new Ctx();
    ctx.table = table;
    ctx.columns = columns;
    ctx.className = notBlank(table.getClassName()) ? table.getClassName() : GenUtils.toPascalCase(GenUtils.stripTablePrefix(table.getTableName()));
    ctx.businessName = notBlank(table.getBusinessName()) ? table.getBusinessName() : GenUtils.toCamelCase(GenUtils.stripTablePrefix(table.getTableName()));
    ctx.moduleName = notBlank(table.getModuleName()) ? table.getModuleName() : "system";
    ctx.functionName = notBlank(table.getFunctionName()) ? table.getFunctionName() : (notBlank(table.getTableComment()) ? table.getTableComment() : ctx.className);
    ctx.entityVar = Character.toLowerCase(ctx.className.charAt(0)) + ctx.className.substring(1);
    ctx.routePath = ctx.moduleName + "/" + ctx.businessName;
    ctx.perm = ctx.moduleName + ":" + ctx.businessName;
    ctx.javaPackage = notBlank(table.getPackageName()) ? table.getPackageName() : ("com.qadmin.modules." + ctx.moduleName + "." + ctx.businessName);
    ctx.pk = pickPk(columns);
    ctx.pkField = ctx.pk != null ? ctx.pk.getJavaField() : "id";
    ctx.pkJavaType = ctx.pk != null ? GenUtils.javaToEntityType(ctx.pk.getJavaType()) : "Long";
    return ctx;
  }

  // 主键列：is_pk='1' 优先，否则取第一列
  private static GenTableColumn pickPk(List<GenTableColumn> columns) {
    for (GenTableColumn c : columns) {
      if ("1".equals(c.getIsPk())) return c;
    }
    return columns.isEmpty() ? null : columns.get(0);
  }

  private static boolean notBlank(String s) {
    return s != null && !s.isEmpty();
  }

  // 去掉单引号与换行，防止破坏生成代码字符串
  private static String safe(String str) {
    if (str == null) return "";
    return str.replace("'", "").replace("\n", " ");
  }

  // 业务列：剔除主键与基类列
  private static List<GenTableColumn> bizColumns(List<GenTableColumn> columns) {
    return columns.stream()
        .filter(c -> !"1".equals(c.getIsPk()) && !GenUtils.BASE_COLUMNS.contains(c.getColumnName()))
        .collect(Collectors.toList());
  }

  // 列过滤：is_query / is_list / is_insert|is_edit（均剔除主键与基类列，避免与 BaseEntity/主键字段重复）
  private static List<GenTableColumn> queryColumns(List<GenTableColumn> columns) {
    return columns.stream()
        .filter(c -> "1".equals(c.getIsQuery()) && !"1".equals(c.getIsPk()) && !GenUtils.BASE_COLUMNS.contains(c.getColumnName()))
        .collect(Collectors.toList());
  }

  private static List<GenTableColumn> listColumns(List<GenTableColumn> columns) {
    return columns.stream()
        .filter(c -> "1".equals(c.getIsList()) && !"1".equals(c.getIsPk()) && !GenUtils.BASE_COLUMNS.contains(c.getColumnName()))
        .collect(Collectors.toList());
  }

  private static List<GenTableColumn> formColumns(List<GenTableColumn> columns) {
    return columns.stream()
        .filter(c -> ("1".equals(c.getIsInsert()) || "1".equals(c.getIsEdit())) && !"1".equals(c.getIsPk()) && !GenUtils.BASE_COLUMNS.contains(c.getColumnName()))
        .collect(Collectors.toList());
  }

  // ========== entity（Java + MyBatis-Plus）==========
  public static String renderEntity(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    List<String> lines = new ArrayList<>();
    boolean needDateTime = bizColumns(columns).stream().anyMatch(c -> "Date".equals(c.getJavaType())) || "Date".equals(ctx.pk == null ? "" : ctx.pk.getJavaType());
    boolean needBigDecimal = bizColumns(columns).stream().anyMatch(c -> "BigDecimal".equals(c.getJavaType()));
    lines.add("package " + ctx.javaPackage + ".entity;");
    lines.add("");
    if (needDateTime) lines.add("import java.time.LocalDateTime;");
    if (needBigDecimal) lines.add("import java.math.BigDecimal;");
    if (needDateTime || needBigDecimal) lines.add("");
    lines.add("import com.baomidou.mybatisplus.annotation.IdType;");
    lines.add("import com.baomidou.mybatisplus.annotation.TableField;");
    lines.add("import com.baomidou.mybatisplus.annotation.TableId;");
    lines.add("import com.baomidou.mybatisplus.annotation.TableName;");
    lines.add("import com.qadmin.common.BaseEntity;");
    lines.add("");
    lines.add("// " + ctx.functionName + "，对应表 " + table.getTableName());
    lines.add("@TableName(\"" + table.getTableName() + "\")");
    lines.add("public class " + ctx.className + " extends BaseEntity {");
    lines.add("");
    // 主键
    lines.add("  @TableId(value = \"" + ctx.pk.getColumnName() + "\", type = IdType.AUTO)");
    lines.add("  private " + ctx.pkJavaType + " " + ctx.pkField + ";");
    // 业务列
    for (GenTableColumn col : bizColumns(columns)) {
      String type = GenUtils.javaToEntityType(col.getJavaType());
      lines.add("");
      lines.add("  // " + (notBlank(col.getColumnComment()) ? col.getColumnComment() : col.getColumnName()));
      lines.add("  @TableField(\"" + col.getColumnName() + "\")");
      lines.add("  private " + type + " " + col.getJavaField() + ";");
    }
    // getter/setter
    lines.add("");
    appendAccessor(lines, "  ", ctx.pkJavaType, ctx.pkField);
    for (GenTableColumn col : bizColumns(columns)) {
      lines.add("");
      appendAccessor(lines, "  ", GenUtils.javaToEntityType(col.getJavaType()), col.getJavaField());
    }
    lines.add("}");
    lines.add("");
    return String.join("\n", lines);
  }

  // 追加 getter/setter（项目风格：单行），indent 为前置缩进（顶层类 2 格，内部类 4 格）
  private static void appendAccessor(List<String> lines, String indent, String type, String field) {
    String pascal = Character.toUpperCase(field.charAt(0)) + field.substring(1);
    lines.add(indent + "public " + type + " get" + pascal + "() { return " + field + "; }");
    lines.add(indent + "public void set" + pascal + "(" + type + " v) { this." + field + " = v; }");
  }

  // ========== mapper ==========
  public static String renderMapper(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    List<String> lines = new ArrayList<>();
    lines.add("package " + ctx.javaPackage + ".mapper;");
    lines.add("");
    lines.add("import com.baomidou.mybatisplus.core.mapper.BaseMapper;");
    lines.add("import " + ctx.javaPackage + ".entity." + ctx.className + ";");
    lines.add("import org.apache.ibatis.annotations.Mapper;");
    lines.add("");
    lines.add("// " + ctx.functionName + " Mapper（@MapperScan 已扫 mapper 段）");
    lines.add("@Mapper");
    lines.add("public interface " + ctx.className + "Mapper extends BaseMapper<" + ctx.className + "> {");
    lines.add("}");
    lines.add("");
    return String.join("\n", lines);
  }

  // ========== dto ==========
  public static String renderDto(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    List<GenTableColumn> queryCols = queryColumns(columns);
    List<GenTableColumn> formCols = formColumns(columns);
    List<String> lines = new ArrayList<>();
    lines.add("package " + ctx.javaPackage + ".dto;");
    lines.add("");
    boolean needDateTime = formCols.stream().anyMatch(c -> "Date".equals(c.getJavaType()));
    boolean needBigDecimal = formCols.stream().anyMatch(c -> "BigDecimal".equals(c.getJavaType()));
    if (needDateTime) lines.add("import java.time.LocalDateTime;");
    if (needBigDecimal) lines.add("import java.math.BigDecimal;");
    if (needDateTime || needBigDecimal) lines.add("");
    lines.add("import com.qadmin.common.PageQuery;");
    lines.add("");
    lines.add("// " + ctx.functionName + " 模块 DTO 集中文件");
    lines.add("public class " + ctx.className + "Dto {");
    lines.add("");
    lines.add("  private " + ctx.className + "Dto() {}");
    lines.add("");
    // 列表查询
    lines.add("  // 查询" + ctx.functionName + "列表");
    lines.add("  public static class Req" + ctx.className + "List extends PageQuery {");
    for (GenTableColumn col : queryCols) {
      String type = GenUtils.javaToEntityType(col.getJavaType());
      lines.add("    private " + type + " " + col.getJavaField() + ";");
    }
    for (GenTableColumn col : queryCols) {
      lines.add("");
      appendAccessor(lines, "    ", GenUtils.javaToEntityType(col.getJavaType()), col.getJavaField());
    }
    lines.add("  }");
    lines.add("");
    // 新增/编辑
    lines.add("  // 新增/编辑" + ctx.functionName + "（编辑时带主键）");
    lines.add("  public static class ReqSave" + ctx.className + " {");
    lines.add("    private " + ctx.pkJavaType + " " + ctx.pkField + ";");
    for (GenTableColumn col : formCols) {
      lines.add("    private " + GenUtils.javaToEntityType(col.getJavaType()) + " " + col.getJavaField() + ";");
    }
    lines.add("    private String remark;");
    lines.add("");
    appendAccessor(lines, "    ", ctx.pkJavaType, ctx.pkField);
    for (GenTableColumn col : formCols) {
      lines.add("");
      appendAccessor(lines, "    ", GenUtils.javaToEntityType(col.getJavaType()), col.getJavaField());
    }
    lines.add("");
    appendAccessor(lines, "    ", "String", "remark");
    lines.add("  }");
    lines.add("}");
    lines.add("");
    return String.join("\n", lines);
  }

  // ========== service ==========
  public static String renderService(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    String mapperVar = ctx.entityVar + "Mapper";
    List<GenTableColumn> queryCols = queryColumns(columns);
    List<GenTableColumn> formCols = formColumns(columns);
    List<String> lines = new ArrayList<>();
    lines.add("package " + ctx.javaPackage + ";");
    lines.add("");
    lines.add("import java.time.LocalDateTime;");
    lines.add("import java.time.ZoneOffset;");
    lines.add("import java.util.List;");
    lines.add("");
    lines.add("import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;");
    lines.add("import com.baomidou.mybatisplus.core.metadata.IPage;");
    lines.add("import com.baomidou.mybatisplus.extension.plugins.pagination.Page;");
    lines.add("import com.qadmin.common.ApiException;");
    lines.add("import com.qadmin.common.PageTable;");
    lines.add("import " + ctx.javaPackage + ".dto." + ctx.className + "Dto;");
    lines.add("import " + ctx.javaPackage + ".entity." + ctx.className + ";");
    lines.add("import " + ctx.javaPackage + ".mapper." + ctx.className + "Mapper;");
    lines.add("import org.springframework.stereotype.Service;");
    lines.add("");
    lines.add("// " + ctx.functionName + " 领域服务");
    lines.add("@Service");
    lines.add("public class " + ctx.className + "Service {");
    lines.add("");
    lines.add("  private final " + ctx.className + "Mapper " + mapperVar + ";");
    lines.add("");
    lines.add("  public " + ctx.className + "Service(" + ctx.className + "Mapper " + mapperVar + ") {");
    lines.add("    this." + mapperVar + " = " + mapperVar + ";");
    lines.add("  }");
    lines.add("");
    // 分页
    lines.add("  // 分页查询" + ctx.functionName);
    lines.add("  public PageTable list(" + ctx.className + "Dto.Req" + ctx.className + "List query) {");
    lines.add("    QueryWrapper<" + ctx.className + "> qw = new QueryWrapper<>();");
    for (GenTableColumn col : queryCols) {
      String field = col.getJavaField();
      String getter = "query.get" + Character.toUpperCase(field.charAt(0)) + field.substring(1) + "()";
      if ("LIKE".equalsIgnoreCase(col.getQueryType())) {
        if ("String".equals(GenUtils.javaToEntityType(col.getJavaType()))) {
          lines.add("    if (" + getter + " != null && !" + getter + ".isEmpty()) qw.like(\"" + col.getColumnName() + "\", " + getter + ");");
        } else {
          lines.add("    if (" + getter + " != null) qw.like(\"" + col.getColumnName() + "\", " + getter + ");");
        }
      } else {
        if ("String".equals(GenUtils.javaToEntityType(col.getJavaType()))) {
          lines.add("    if (" + getter + " != null && !" + getter + ".isEmpty()) qw.eq(\"" + col.getColumnName() + "\", " + getter + ");");
        } else {
          lines.add("    if (" + getter + " != null) qw.eq(\"" + col.getColumnName() + "\", " + getter + ");");
        }
      }
    }
    lines.add("    qw.orderByDesc(\"" + ctx.pk.getColumnName() + "\");");
    lines.add("    Page<" + ctx.className + "> page = new Page<>(query.getPageNum(), query.getPageSize());");
    lines.add("    IPage<" + ctx.className + "> result = " + mapperVar + ".selectPage(page, qw);");
    lines.add("    return new PageTable(result.getRecords(), result.getTotal());");
    lines.add("  }");
    lines.add("");
    // 详情
    lines.add("  // 通过 id 查" + ctx.functionName);
    lines.add("  public " + ctx.className + " findById(" + ctx.pkJavaType + " " + ctx.pkField + ") {");
    lines.add("    return " + mapperVar + ".selectById(" + ctx.pkField + ");");
    lines.add("  }");
    lines.add("");
    // 新增/编辑
    lines.add("  // 新增或编辑" + ctx.functionName);
    lines.add("  public void addOrUpdate(" + ctx.className + "Dto.ReqSave" + ctx.className + " dto, String userName) {");
    lines.add("    " + ctx.className + " entity = new " + ctx.className + "();");
    for (GenTableColumn col : formCols) {
      String pascal = Character.toUpperCase(col.getJavaField().charAt(0)) + col.getJavaField().substring(1);
      lines.add("    entity.set" + pascal + "(dto.get" + pascal + "());");
    }
    lines.add("    entity.setRemark(dto.getRemark());");
    String pkPascal = Character.toUpperCase(ctx.pkField.charAt(0)) + ctx.pkField.substring(1);
    lines.add("    if (dto.get" + pkPascal + "() != null) {");
    lines.add("      " + ctx.className + " exist = " + mapperVar + ".selectById(dto.get" + pkPascal + "());");
    lines.add("      if (exist == null) throw new ApiException(\"" + ctx.functionName + "不存在\");");
    lines.add("      entity.set" + pkPascal + "(dto.get" + pkPascal + "());");
    lines.add("      entity.setUpdateBy(userName);");
    lines.add("      entity.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));");
    lines.add("      " + mapperVar + ".updateById(entity);");
    lines.add("    } else {");
    lines.add("      entity.setCreateBy(userName);");
    lines.add("      entity.setUpdateBy(userName);");
    lines.add("      " + mapperVar + ".insert(entity);");
    lines.add("    }");
    lines.add("  }");
    lines.add("");
    // 批量删除
    lines.add("  // 批量删除" + ctx.functionName);
    lines.add("  public void delete(List<" + ctx.pkJavaType + "> ids) {");
    lines.add("    if (ids == null || ids.isEmpty()) return;");
    lines.add("    " + mapperVar + ".deleteByIds(ids);");
    lines.add("  }");
    lines.add("}");
    lines.add("");
    return String.join("\n", lines);
  }

  // ========== controller ==========
  public static String renderController(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    String svc = ctx.entityVar + "Service";
    List<String> lines = new ArrayList<>();
    lines.add("package " + ctx.javaPackage + ";");
    lines.add("");
    lines.add("import java.util.ArrayList;");
    lines.add("import java.util.List;");
    lines.add("");
    lines.add("import com.qadmin.common.AuthHolder;");
    lines.add("import com.qadmin.common.DataObj;");
    lines.add("import com.qadmin.common.PageTable;");
    lines.add("import com.qadmin.common.anno.RequiresPermissions;");
    lines.add("import " + ctx.javaPackage + ".dto." + ctx.className + "Dto;");
    lines.add("import " + ctx.javaPackage + ".entity." + ctx.className + ";");
    lines.add("import org.springframework.web.bind.annotation.DeleteMapping;");
    lines.add("import org.springframework.web.bind.annotation.GetMapping;");
    lines.add("import org.springframework.web.bind.annotation.ModelAttribute;");
    lines.add("import org.springframework.web.bind.annotation.PathVariable;");
    lines.add("import org.springframework.web.bind.annotation.PostMapping;");
    lines.add("import org.springframework.web.bind.annotation.PutMapping;");
    lines.add("import org.springframework.web.bind.annotation.RequestBody;");
    lines.add("import org.springframework.web.bind.annotation.RequestMapping;");
    lines.add("import org.springframework.web.bind.annotation.RestController;");
    lines.add("");
    lines.add("// " + ctx.functionName + " 控制器");
    lines.add("@RestController");
    lines.add("@RequestMapping(\"" + ctx.routePath + "\")");
    lines.add("public class " + ctx.className + "Controller {");
    lines.add("");
    lines.add("  private final " + ctx.className + "Service " + svc + ";");
    lines.add("");
    lines.add("  public " + ctx.className + "Controller(" + ctx.className + "Service " + svc + ") {");
    lines.add("    this." + svc + " = " + svc + ";");
    lines.add("  }");
    lines.add("");
    // 分页
    lines.add("  // 分页查询");
    lines.add("  @GetMapping(\"/list\")");
    lines.add("  @RequiresPermissions(\"" + ctx.perm + ":query\")");
    lines.add("  public PageTable list(@ModelAttribute " + ctx.className + "Dto.Req" + ctx.className + "List query) {");
    lines.add("    return " + svc + ".list(query);");
    lines.add("  }");
    lines.add("");
    // 详情（须在 /list 之后）
    lines.add("  // 通过 id 查详情（须声明在 /list 之后）");
    lines.add("  @GetMapping(\"/{" + ctx.pkField + "}\")");
    lines.add("  @RequiresPermissions(\"" + ctx.perm + ":query\")");
    lines.add("  public DataObj<" + ctx.className + "> one(@PathVariable " + ctx.pkJavaType + " " + ctx.pkField + ") {");
    lines.add("    return DataObj.create(" + svc + ".findById(" + ctx.pkField + "));");
    lines.add("  }");
    lines.add("");
    // 新增
    lines.add("  // 新增");
    lines.add("  @PostMapping");
    lines.add("  @RequiresPermissions(\"" + ctx.perm + ":add\")");
    lines.add("  public Object add(@RequestBody " + ctx.className + "Dto.ReqSave" + ctx.className + " dto) {");
    String pkPascal = Character.toUpperCase(ctx.pkField.charAt(0)) + ctx.pkField.substring(1);
    lines.add("    dto.set" + pkPascal + "(null);");
    lines.add("    " + svc + ".addOrUpdate(dto, AuthHolder.userName());");
    lines.add("    return null;");
    lines.add("  }");
    lines.add("");
    // 修改
    lines.add("  // 修改");
    lines.add("  @PutMapping");
    lines.add("  @RequiresPermissions(\"" + ctx.perm + ":edit\")");
    lines.add("  public Object update(@RequestBody " + ctx.className + "Dto.ReqSave" + ctx.className + " dto) {");
    lines.add("    " + svc + ".addOrUpdate(dto, AuthHolder.userName());");
    lines.add("    return null;");
    lines.add("  }");
    lines.add("");
    // 删除
    lines.add("  // 删除（批量，逗号串）");
    lines.add("  @DeleteMapping(\"/{ids}\")");
    lines.add("  @RequiresPermissions(\"" + ctx.perm + ":remove\")");
    lines.add("  public Object delete(@PathVariable String ids) {");
    lines.add("    " + svc + ".delete(splitIds(ids));");
    lines.add("    return null;");
    lines.add("  }");
    lines.add("");
    // splitIds
    lines.add("  // 逗号串 → id 列表");
    lines.add("  private List<" + ctx.pkJavaType + "> splitIds(String ids) {");
    lines.add("    List<" + ctx.pkJavaType + "> list = new ArrayList<>();");
    lines.add("    if (ids == null || ids.isEmpty()) return list;");
    lines.add("    for (String s : ids.split(\",\")) {");
    lines.add("      String t = s.trim();");
    lines.add("      if (!t.isEmpty()) list.add(" + ctx.pkJavaType + ".valueOf(t));");
    lines.add("    }");
    lines.add("    return list;");
    lines.add("  }");
    lines.add("}");
    lines.add("");
    return String.join("\n", lines);
  }

  // ========== 前端 api（就地 http_api.js）==========
  public static String renderApi(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    String c = ctx.className;
    String p = ctx.routePath;
    List<String> lines = new ArrayList<>();
    lines.add("import request from '@/libs/request'");
    lines.add("");
    lines.add("// " + ctx.functionName);
    lines.add("export const list" + c + " = (params) => request({ url: '/" + p + "/list', method: 'GET', params })");
    lines.add("export const get" + c + " = (id) => request({ url: `/" + p + "/${id}`, method: 'GET' })");
    lines.add("export const add" + c + " = (data) => request({ url: '/" + p + "', method: 'POST', data })");
    lines.add("export const update" + c + " = (data) => request({ url: '/" + p + "', method: 'PUT', data })");
    lines.add("export const del" + c + " = (ids) => request({ url: `/" + p + "/${ids}`, method: 'DELETE' })");
    lines.add("");
    return String.join("\n", lines);
  }

  // ========== 前端 Vue 页面（Element Plus + script setup）==========
  public static String renderVue(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    String c = ctx.className;
    List<GenTableColumn> queryCols = queryColumns(columns);
    List<GenTableColumn> listCols = listColumns(columns);
    List<GenTableColumn> formCols = formColumns(columns);
    List<String> l = new ArrayList<>();
    l.add("<template>");
    l.add("  <div class=\"app-container\">");
    // 搜索
    l.add("    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\" v-show=\"showSearch\">");
    for (GenTableColumn col : queryCols) {
      l.add("      <el-form-item label=\"" + safe(col.getColumnComment()) + "\" prop=\"" + col.getJavaField() + "\">");
      l.add("        <el-input v-model=\"queryParams." + col.getJavaField() + "\" placeholder=\"请输入" + safe(col.getColumnComment()) + "\" clearable @keyup.enter=\"handleQuery\" />");
      l.add("      </el-form-item>");
    }
    l.add("      <el-form-item>");
    l.add("        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>");
    l.add("        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>");
    l.add("      </el-form-item>");
    l.add("    </el-form>");
    // 操作栏
    l.add("    <el-row :gutter=\"10\" class=\"mb8\">");
    l.add("      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['" + ctx.perm + ":add']\">新增</el-button></el-col>");
    l.add("      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['" + ctx.perm + ":remove']\">删除</el-button></el-col>");
    l.add("    </el-row>");
    // 表格
    l.add("    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">");
    l.add("      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />");
    for (GenTableColumn col : listCols) {
      l.add("      <el-table-column label=\"" + safe(col.getColumnComment()) + "\" align=\"center\" prop=\"" + col.getJavaField() + "\" />");
    }
    l.add("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">");
    l.add("        <template #default=\"scope\">");
    l.add("          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['" + ctx.perm + ":edit']\">修改</el-button>");
    l.add("          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['" + ctx.perm + ":remove']\">删除</el-button>");
    l.add("        </template>");
    l.add("      </el-table-column>");
    l.add("    </el-table>");
    l.add("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />");
    // 弹窗
    l.add("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>");
    l.add("      <el-form ref=\"formRef\" :model=\"form\" :rules=\"rules\" label-width=\"100px\">");
    for (GenTableColumn col : formCols) {
      l.add("        <el-form-item label=\"" + safe(col.getColumnComment()) + "\" prop=\"" + col.getJavaField() + "\">");
      if ("textarea".equals(col.getHtmlType())) {
        l.add("          <el-input v-model=\"form." + col.getJavaField() + "\" type=\"textarea\" placeholder=\"请输入" + safe(col.getColumnComment()) + "\" />");
      } else {
        l.add("          <el-input v-model=\"form." + col.getJavaField() + "\" placeholder=\"请输入" + safe(col.getColumnComment()) + "\" />");
      }
      l.add("        </el-form-item>");
    }
    l.add("      </el-form>");
    l.add("      <template #footer>");
    l.add("        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>");
    l.add("        <el-button @click=\"cancel\">取 消</el-button>");
    l.add("      </template>");
    l.add("    </el-dialog>");
    l.add("  </div>");
    l.add("</template>");
    l.add("");
    // script
    l.add("<script setup>");
    l.add("import { list" + c + ", get" + c + ", add" + c + ", update" + c + ", del" + c + " } from './http_api'");
    l.add("");
    l.add("const { proxy } = getCurrentInstance()");
    l.add("const list = ref([])");
    l.add("const open = ref(false)");
    l.add("const loading = ref(true)");
    l.add("const showSearch = ref(true)");
    l.add("const ids = ref([])");
    l.add("const total = ref(0)");
    l.add("const title = ref('')");
    String qInit = queryCols.stream().map(col -> col.getJavaField() + ": undefined").collect(Collectors.joining(", "));
    l.add("const queryParams = ref({ pageNum: 1, pageSize: 10" + (qInit.isEmpty() ? "" : ", " + qInit) + " })");
    l.add("const form = ref({})");
    l.add("const formRef = ref()");
    l.add("const queryRef = ref()");
    l.add("const rules = {}");
    l.add("");
    l.add("function getList() {");
    l.add("  loading.value = true");
    l.add("  list" + c + "(queryParams.value).then((response) => {");
    l.add("    list.value = response.rows");
    l.add("    total.value = response.total");
    l.add("    loading.value = false");
    l.add("  })");
    l.add("}");
    l.add("function handleQuery() { queryParams.value.pageNum = 1; getList() }");
    l.add("function resetQuery() { proxy.resetForm('queryRef'); handleQuery() }");
    l.add("function handleSelectionChange(selection) { ids.value = selection.map((item) => item." + ctx.pkField + ") }");
    l.add("function reset() { form.value = {}; proxy.resetForm('formRef') }");
    l.add("function cancel() { open.value = false; reset() }");
    l.add("function handleAdd() { reset(); open.value = true; title.value = '新增" + ctx.functionName + "' }");
    l.add("function handleUpdate(row) {");
    l.add("  reset()");
    l.add("  get" + c + "(row." + ctx.pkField + ").then((response) => { form.value = response.data; open.value = true; title.value = '修改" + ctx.functionName + "' })");
    l.add("}");
    l.add("function submitForm() {");
    l.add("  formRef.value.validate((valid) => {");
    l.add("    if (!valid) return");
    l.add("    const action = form.value." + ctx.pkField + " ? update" + c + " : add" + c);
    l.add("    action(form.value).then(() => {");
    l.add("      proxy.$modal.msgSuccess(form.value." + ctx.pkField + " ? '修改成功' : '新增成功')");
    l.add("      open.value = false");
    l.add("      getList()");
    l.add("    })");
    l.add("  })");
    l.add("}");
    l.add("function handleDelete(row) {");
    l.add("  const delIds = row ? [row." + ctx.pkField + "] : ids.value");
    l.add("  proxy.$modal.confirm('确认删除选中的" + ctx.functionName + "？').then(() => {");
    l.add("    return del" + c + "(delIds.join(','))");
    l.add("  }).then(() => { getList(); proxy.$modal.msgSuccess('删除成功') }).catch(() => {})");
    l.add("}");
    l.add("");
    l.add("getList()");
    l.add("</script>");
    l.add("");
    return String.join("\n", l);
  }

  // ========== 菜单 SQL ==========
  public static String renderSql(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    long parent = table.getParentMenuId() == null ? 0 : table.getParentMenuId();
    List<String> l = new ArrayList<>();
    l.add("-- " + ctx.functionName + " 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）");
    l.add("-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面");
    l.add("INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)");
    l.add("VALUES ('" + ctx.functionName + "', " + parent + ", 1, '" + ctx.businessName + "', '" + ctx.moduleName + "/" + ctx.businessName + "/index', 'C', '" + ctx.perm + ":list', '#');");
    l.add("-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id");
    l.add("-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES");
    l.add("--   ('" + ctx.functionName + "查询', @menuId, 1, 'F', '" + ctx.perm + ":query'),");
    l.add("--   ('" + ctx.functionName + "新增', @menuId, 2, 'F', '" + ctx.perm + ":add'),");
    l.add("--   ('" + ctx.functionName + "修改', @menuId, 3, 'F', '" + ctx.perm + ":edit'),");
    l.add("--   ('" + ctx.functionName + "删除', @menuId, 4, 'F', '" + ctx.perm + ":remove');");
    l.add("");
    return String.join("\n", l);
  }

  // 生成全部产物：返回有序 {相对路径: 源码}（对齐 NestJS renderAll，后端产物换成 Java 五件套）
  public static Map<String, String> renderAll(GenTable table, List<GenTableColumn> columns) {
    Ctx ctx = buildCtx(table, columns);
    String pkgPath = ctx.javaPackage.replace('.', '/');
    Map<String, String> files = new LinkedHashMap<>();
    files.put("server/" + pkgPath + "/entity/" + ctx.className + ".java", renderEntity(table, columns));
    files.put("server/" + pkgPath + "/mapper/" + ctx.className + "Mapper.java", renderMapper(table, columns));
    files.put("server/" + pkgPath + "/dto/" + ctx.className + "Dto.java", renderDto(table, columns));
    files.put("server/" + pkgPath + "/" + ctx.className + "Service.java", renderService(table, columns));
    files.put("server/" + pkgPath + "/" + ctx.className + "Controller.java", renderController(table, columns));
    files.put("ui/views/" + ctx.routePath + "/index.vue", renderVue(table, columns));
    files.put("ui/views/" + ctx.routePath + "/http_api.js", renderApi(table, columns));
    files.put("sql/" + ctx.businessName + "_menu.sql", renderSql(table, columns));
    return files;
  }
}
