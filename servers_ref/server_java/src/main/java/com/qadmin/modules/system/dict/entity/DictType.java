package com.qadmin.modules.system.dict.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 字典类型实体（对齐 NestJS dict_type.entity.ts，表名 sys_dict_type，主键列 dict_id，物理删）
@TableName("sys_dict_type")
public class DictType extends BaseEntity {

  @TableId(value = "dict_id", type = IdType.AUTO)
  private Integer dictId;

  @TableField("dict_name")
  private String dictName;

  @TableField("dict_type")
  private String dictType;

  // 状态（0正常 1停用）
  @TableField("status")
  private String status;

  public Integer getDictId() { return dictId; }
  public void setDictId(Integer v) { this.dictId = v; }

  public String getDictName() { return dictName; }
  public void setDictName(String v) { this.dictName = v; }

  public String getDictType() { return dictType; }
  public void setDictType(String v) { this.dictType = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}
