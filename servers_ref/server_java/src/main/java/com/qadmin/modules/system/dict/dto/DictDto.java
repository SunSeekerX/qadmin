package com.qadmin.modules.system.dict.dto;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.Size;

// 字典模块 DTO 集中文件（对齐 NestJS dict/dto/req-dict.dto.ts）
public class DictDto {

  private DictDto() {}

  // 新增/编辑字典类型（对齐 ReqAddDictTypeDto，编辑时带 dictId）
  public static class ReqSaveDictType {
    private Integer dictId;
    private String dictName;
    @Size(max = 100)
    private String dictType;
    private String status;
    private String remark;

    public Integer getDictId() { return dictId; }
    public void setDictId(Integer v) { this.dictId = v; }

    public String getDictName() { return dictName; }
    public void setDictName(String v) { this.dictName = v; }

    public String getDictType() { return dictType; }
    public void setDictType(String v) { this.dictType = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 查询字典类型列表（对齐 ReqDictTypeListDto），含时间区间
  public static class ReqDictTypeList extends PageQuery {
    private String dictName;
    private String dictType;
    private String status;
    private String beginTime;
    private String endTime;

    public String getDictName() { return dictName; }
    public void setDictName(String v) { this.dictName = v; }

    public String getDictType() { return dictType; }
    public void setDictType(String v) { this.dictType = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }

  // 查询字典数据列表（对齐 ReqDictDataListDto）
  public static class ReqDictDataList extends PageQuery {
    private String dictType;
    private String dictLabel;
    private String status;

    public String getDictType() { return dictType; }
    public void setDictType(String v) { this.dictType = v; }

    public String getDictLabel() { return dictLabel; }
    public void setDictLabel(String v) { this.dictLabel = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 新增/编辑字典数据（对齐 ReqAddDictDataDto/ReqUpdateDictDataDto，编辑时带 dictCode）
  public static class ReqSaveDictData {
    private Integer dictCode;
    private Integer dictSort;
    private String dictLabel;
    private String dictValue;
    private String cssClass;
    private String listClass;
    private String isDefault;
    private String status;
    private String dictType;
    private String remark;

    public Integer getDictCode() { return dictCode; }
    public void setDictCode(Integer v) { this.dictCode = v; }

    public Integer getDictSort() { return dictSort; }
    public void setDictSort(Integer v) { this.dictSort = v; }

    public String getDictLabel() { return dictLabel; }
    public void setDictLabel(String v) { this.dictLabel = v; }

    public String getDictValue() { return dictValue; }
    public void setDictValue(String v) { this.dictValue = v; }

    public String getCssClass() { return cssClass; }
    public void setCssClass(String v) { this.cssClass = v; }

    public String getListClass() { return listClass; }
    public void setListClass(String v) { this.listClass = v; }

    public String getIsDefault() { return isDefault; }
    public void setIsDefault(String v) { this.isDefault = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getDictType() { return dictType; }
    public void setDictType(String v) { this.dictType = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }
}
