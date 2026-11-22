package com.qadmin.modules.monitor.frontend;
import com.baomidou.mybatisplus.annotation.*;
import java.time.LocalDateTime;
@TableName("mon_frontend_alert")
public class FrontendAlertEntity {
  @TableId(value="id",type=IdType.INPUT) private String id;
  private String state; private String payload;
  @TableField("updated_at") private LocalDateTime updatedAt;
  public String getId(){return id;} public void setId(String v){id=v;}
  public String getState(){return state;} public void setState(String v){state=v;}
  public String getPayload(){return payload;} public void setPayload(String v){payload=v;}
  public LocalDateTime getUpdatedAt(){return updatedAt;} public void setUpdatedAt(LocalDateTime v){updatedAt=v;}
}
