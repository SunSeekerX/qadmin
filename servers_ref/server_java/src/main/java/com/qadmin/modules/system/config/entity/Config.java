package com.qadmin.modules.system.config.entity;

import com.alibaba.excel.annotation.ExcelProperty;
import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 参数配置实体（对齐 NestJS sys-config.entity.ts，表名 sys_config，主键列 config_id，物理删）
// 导出走 ConfigExcelUtil（config_type 经 sys_yes_no 字典翻译），@ExcelProperty 仅作列名标注参考
@TableName("sys_config")
public class Config extends BaseEntity {

  @TableId(value = "config_id", type = IdType.AUTO)
  @ExcelProperty("参数主键")
  private Integer configId;

  @TableField("config_name")
  @ExcelProperty("参数名称")
  private String configName;

  @TableField("config_key")
  @ExcelProperty("参数键名")
  private String configKey;

  @TableField("config_value")
  @ExcelProperty("参数键值")
  private String configValue;

  // 系统内置（Y是 N否）
  @TableField("config_type")
  @ExcelProperty("系统内置")
  private String configType;

  public Integer getConfigId() { return configId; }
  public void setConfigId(Integer v) { this.configId = v; }

  public String getConfigName() { return configName; }
  public void setConfigName(String v) { this.configName = v; }

  public String getConfigKey() { return configKey; }
  public void setConfigKey(String v) { this.configKey = v; }

  public String getConfigValue() { return configValue; }
  public void setConfigValue(String v) { this.configValue = v; }

  public String getConfigType() { return configType; }
  public void setConfigType(String v) { this.configType = v; }
}
