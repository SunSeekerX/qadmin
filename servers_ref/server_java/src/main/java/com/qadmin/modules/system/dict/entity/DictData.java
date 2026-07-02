package com.qadmin.modules.system.dict.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 字典数据实体（对齐 NestJS dict_data.entity.ts，表名 sys_dict_data，主键列就叫 dict_data，物理删）
// 字典类型关联列 dict_type_dict_id（init.sql 列名，必须显式 @TableField），程序化关联 sys_dict_type.dict_id
@TableName("sys_dict_data")
public class DictData extends BaseEntity {

  @TableId(value = "dict_data", type = IdType.AUTO)
  private Integer dictCode;

  @TableField("dict_sort")
  private Integer dictSort;

  @TableField("dict_label")
  private String dictLabel;

  @TableField("dict_value")
  private String dictValue;

  @TableField("css_class")
  private String cssClass;

  @TableField("list_class")
  private String listClass;

  // 是否默认（Y是 N否）
  @TableField("is_default")
  private String isDefault;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

  // 字典类型外键列（init.sql 列名 dict_type_dict_id）。前端用 dictType 字符串，service 负责互转
  @TableField("dict_type_dict_id")
  private Integer dictTypeDictId;

  // 非 DB 列：详情/列表回显时挂字典类型字符串（对齐 NestJS 关联对象的 dictType）
  @TableField(exist = false)
  private String dictType;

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

  public Integer getDictTypeDictId() { return dictTypeDictId; }
  public void setDictTypeDictId(Integer v) { this.dictTypeDictId = v; }

  public String getDictType() { return dictType; }
  public void setDictType(String v) { this.dictType = v; }
}
