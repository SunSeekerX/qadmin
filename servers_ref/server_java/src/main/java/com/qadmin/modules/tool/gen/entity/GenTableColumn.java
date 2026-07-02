package com.qadmin.modules.tool.gen.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 代码生成字段表（对齐 NestJS gen_table_column.entity.ts）。主键 bigint → Long，物理删
// javaType 保留 RuoYi 风格下拉值（Long/String/Integer/Double/BigDecimal/Date/Boolean）
@TableName("gen_table_column")
public class GenTableColumn extends BaseEntity {

  @TableId(value = "column_id", type = IdType.AUTO)
  private Long columnId;

  @TableField("table_id")
  private Long tableId;

  @TableField("column_name")
  private String columnName;

  @TableField("column_comment")
  private String columnComment;

  @TableField("column_type")
  private String columnType;

  @TableField("java_type")
  private String javaType;

  @TableField("java_field")
  private String javaField;

  @TableField("is_pk")
  private String isPk;

  @TableField("is_increment")
  private String isIncrement;

  @TableField("is_required")
  private String isRequired;

  @TableField("is_insert")
  private String isInsert;

  @TableField("is_edit")
  private String isEdit;

  @TableField("is_list")
  private String isList;

  @TableField("is_query")
  private String isQuery;

  @TableField("query_type")
  private String queryType;

  @TableField("html_type")
  private String htmlType;

  @TableField("dict_type")
  private String dictType;

  @TableField("sort")
  private Integer sort;

  public Long getColumnId() { return columnId; }
  public void setColumnId(Long v) { this.columnId = v; }

  public Long getTableId() { return tableId; }
  public void setTableId(Long v) { this.tableId = v; }

  public String getColumnName() { return columnName; }
  public void setColumnName(String v) { this.columnName = v; }

  public String getColumnComment() { return columnComment; }
  public void setColumnComment(String v) { this.columnComment = v; }

  public String getColumnType() { return columnType; }
  public void setColumnType(String v) { this.columnType = v; }

  public String getJavaType() { return javaType; }
  public void setJavaType(String v) { this.javaType = v; }

  public String getJavaField() { return javaField; }
  public void setJavaField(String v) { this.javaField = v; }

  public String getIsPk() { return isPk; }
  public void setIsPk(String v) { this.isPk = v; }

  public String getIsIncrement() { return isIncrement; }
  public void setIsIncrement(String v) { this.isIncrement = v; }

  public String getIsRequired() { return isRequired; }
  public void setIsRequired(String v) { this.isRequired = v; }

  public String getIsInsert() { return isInsert; }
  public void setIsInsert(String v) { this.isInsert = v; }

  public String getIsEdit() { return isEdit; }
  public void setIsEdit(String v) { this.isEdit = v; }

  public String getIsList() { return isList; }
  public void setIsList(String v) { this.isList = v; }

  public String getIsQuery() { return isQuery; }
  public void setIsQuery(String v) { this.isQuery = v; }

  public String getQueryType() { return queryType; }
  public void setQueryType(String v) { this.queryType = v; }

  public String getHtmlType() { return htmlType; }
  public void setHtmlType(String v) { this.htmlType = v; }

  public String getDictType() { return dictType; }
  public void setDictType(String v) { this.dictType = v; }

  public Integer getSort() { return sort; }
  public void setSort(Integer v) { this.sort = v; }
}
