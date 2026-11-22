package com.qadmin.modules.monitor.frontend;
import com.baomidou.mybatisplus.annotation.*;
import com.qadmin.common.BaseEntity;
@TableName("mon_frontend_config")
public class FrontendConfigEntity extends BaseEntity {
  @TableId(value="id",type=IdType.INPUT) private Integer id;
  @TableField("config") private String config;
  public Integer getId(){return id;} public void setId(Integer v){id=v;}
  public String getConfig(){return config;} public void setConfig(String v){config=v;}
}
