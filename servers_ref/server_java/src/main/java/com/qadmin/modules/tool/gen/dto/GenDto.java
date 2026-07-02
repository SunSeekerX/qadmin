package com.qadmin.modules.tool.gen.dto;

import java.util.List;

import com.qadmin.common.PageQuery;
import com.qadmin.modules.tool.gen.entity.GenTableColumn;

// 代码生成模块 DTO 集中文件（对齐 NestJS gen.dto.ts）
public class GenDto {

  private GenDto() {}

  // 已导入生成表列表查询（对齐 ReqGenTableListDto）
  public static class ReqGenTableList extends PageQuery {
    private String tableName;
    private String tableComment;

    public String getTableName() { return tableName; }
    public void setTableName(String v) { this.tableName = v; }

    public String getTableComment() { return tableComment; }
    public void setTableComment(String v) { this.tableComment = v; }
  }

  // DB 待导入表列表查询（对齐 ReqDbTableListDto）
  public static class ReqDbTableList extends PageQuery {
    private String tableName;
    private String tableComment;

    public String getTableName() { return tableName; }
    public void setTableName(String v) { this.tableName = v; }

    public String getTableComment() { return tableComment; }
    public void setTableComment(String v) { this.tableComment = v; }
  }

  // 修改生成配置（表 + 字段，对齐 UpdateGenTableDto）。前端 editTable.vue 提交整张表 + columns
  public static class ReqUpdateGenTable {
    private Long tableId;
    private String tableComment;
    private String className;
    private String functionName;
    private String functionAuthor;
    private String remark;
    private String genType;
    private String genPath;
    private String moduleName;
    private String businessName;
    private String packageName;
    private Long parentMenuId;
    private String tplCategory;
    private String treeCode;
    private String treeName;
    private String treeParentCode;
    private String subTableName;
    private String subTableFkName;
    private List<GenTableColumn> columns;

    public Long getTableId() { return tableId; }
    public void setTableId(Long v) { this.tableId = v; }

    public String getTableComment() { return tableComment; }
    public void setTableComment(String v) { this.tableComment = v; }

    public String getClassName() { return className; }
    public void setClassName(String v) { this.className = v; }

    public String getFunctionName() { return functionName; }
    public void setFunctionName(String v) { this.functionName = v; }

    public String getFunctionAuthor() { return functionAuthor; }
    public void setFunctionAuthor(String v) { this.functionAuthor = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }

    public String getGenType() { return genType; }
    public void setGenType(String v) { this.genType = v; }

    public String getGenPath() { return genPath; }
    public void setGenPath(String v) { this.genPath = v; }

    public String getModuleName() { return moduleName; }
    public void setModuleName(String v) { this.moduleName = v; }

    public String getBusinessName() { return businessName; }
    public void setBusinessName(String v) { this.businessName = v; }

    public String getPackageName() { return packageName; }
    public void setPackageName(String v) { this.packageName = v; }

    public Long getParentMenuId() { return parentMenuId; }
    public void setParentMenuId(Long v) { this.parentMenuId = v; }

    public String getTplCategory() { return tplCategory; }
    public void setTplCategory(String v) { this.tplCategory = v; }

    public String getTreeCode() { return treeCode; }
    public void setTreeCode(String v) { this.treeCode = v; }

    public String getTreeName() { return treeName; }
    public void setTreeName(String v) { this.treeName = v; }

    public String getTreeParentCode() { return treeParentCode; }
    public void setTreeParentCode(String v) { this.treeParentCode = v; }

    public String getSubTableName() { return subTableName; }
    public void setSubTableName(String v) { this.subTableName = v; }

    public String getSubTableFkName() { return subTableFkName; }
    public void setSubTableFkName(String v) { this.subTableFkName = v; }

    public List<GenTableColumn> getColumns() { return columns; }
    public void setColumns(List<GenTableColumn> v) { this.columns = v; }
  }
}
