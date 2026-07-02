package com.qadmin.modules.tool.gen.entity;

import java.util.List;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 代码生成业务表（对齐 NestJS gen_table.entity.ts）。主键 bigint → Long，物理删，无软删列
@TableName("gen_table")
public class GenTable extends BaseEntity {

  @TableId(value = "table_id", type = IdType.AUTO)
  private Long tableId;

  @TableField("table_name")
  private String tableName;

  @TableField("table_comment")
  private String tableComment;

  @TableField("class_name")
  private String className;

  @TableField("tpl_category")
  private String tplCategory;

  @TableField("package_name")
  private String packageName;

  @TableField("module_name")
  private String moduleName;

  @TableField("business_name")
  private String businessName;

  @TableField("function_name")
  private String functionName;

  @TableField("function_author")
  private String functionAuthor;

  @TableField("gen_type")
  private String genType;

  @TableField("gen_path")
  private String genPath;

  @TableField("parent_menu_id")
  private Long parentMenuId;

  @TableField("tree_code")
  private String treeCode;

  @TableField("tree_parent_code")
  private String treeParentCode;

  @TableField("tree_name")
  private String treeName;

  @TableField("sub_table_name")
  private String subTableName;

  @TableField("sub_table_fk_name")
  private String subTableFkName;

  // 非持久化：getInfo 时挂载字段列表，供前端编辑/生成
  @TableField(exist = false)
  private List<GenTableColumn> columns;

  public Long getTableId() { return tableId; }
  public void setTableId(Long v) { this.tableId = v; }

  public String getTableName() { return tableName; }
  public void setTableName(String v) { this.tableName = v; }

  public String getTableComment() { return tableComment; }
  public void setTableComment(String v) { this.tableComment = v; }

  public String getClassName() { return className; }
  public void setClassName(String v) { this.className = v; }

  public String getTplCategory() { return tplCategory; }
  public void setTplCategory(String v) { this.tplCategory = v; }

  public String getPackageName() { return packageName; }
  public void setPackageName(String v) { this.packageName = v; }

  public String getModuleName() { return moduleName; }
  public void setModuleName(String v) { this.moduleName = v; }

  public String getBusinessName() { return businessName; }
  public void setBusinessName(String v) { this.businessName = v; }

  public String getFunctionName() { return functionName; }
  public void setFunctionName(String v) { this.functionName = v; }

  public String getFunctionAuthor() { return functionAuthor; }
  public void setFunctionAuthor(String v) { this.functionAuthor = v; }

  public String getGenType() { return genType; }
  public void setGenType(String v) { this.genType = v; }

  public String getGenPath() { return genPath; }
  public void setGenPath(String v) { this.genPath = v; }

  public Long getParentMenuId() { return parentMenuId; }
  public void setParentMenuId(Long v) { this.parentMenuId = v; }

  public String getTreeCode() { return treeCode; }
  public void setTreeCode(String v) { this.treeCode = v; }

  public String getTreeParentCode() { return treeParentCode; }
  public void setTreeParentCode(String v) { this.treeParentCode = v; }

  public String getTreeName() { return treeName; }
  public void setTreeName(String v) { this.treeName = v; }

  public String getSubTableName() { return subTableName; }
  public void setSubTableName(String v) { this.subTableName = v; }

  public String getSubTableFkName() { return subTableFkName; }
  public void setSubTableFkName(String v) { this.subTableFkName = v; }

  public List<GenTableColumn> getColumns() { return columns; }
  public void setColumns(List<GenTableColumn> v) { this.columns = v; }
}
