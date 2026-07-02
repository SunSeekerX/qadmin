package com.qadmin.modules.system.config.dto;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.Pattern;
import jakarta.validation.constraints.Size;

// 参数配置模块 DTO 集中文件（对齐 NestJS sys-config/dto/req-sys-config.dto.ts）
public class ConfigDto {

  private ConfigDto() {}

  // 新增/编辑参数（对齐 ReqAddConfigDto，编辑时带 configId）
  public static class ReqSaveConfig {
    private Integer configId;
    private String configName;
    // 超 DB 列长应 400 非入库 500（对齐 NestJS 校验）
    @Size(max = 100)
    private String configKey;
    @Size(max = 500)
    private String configValue;
    // 系统内置标识只接受 Y/N，传其他值应 400
    @Pattern(regexp = "[YN]")
    private String configType;
    private String remark;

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

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 查询参数列表（对齐 ReqConfigListDto），含时间区间
  public static class ReqConfigList extends PageQuery {
    private String configName;
    private String configKey;
    private String configType;
    private String beginTime;
    private String endTime;

    public String getConfigName() { return configName; }
    public void setConfigName(String v) { this.configName = v; }

    public String getConfigKey() { return configKey; }
    public void setConfigKey(String v) { this.configKey = v; }

    public String getConfigType() { return configType; }
    public void setConfigType(String v) { this.configType = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }
}
