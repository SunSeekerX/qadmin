package com.qadmin.modules.system.notify.dto;

import java.util.List;
import java.util.Map;

import com.qadmin.common.PageQuery;

// 站内信模块 DTO 集中文件（对齐 NestJS notify/notify.dto.ts）
public class NotifyDto {

  private NotifyDto() {}

  // 新增/编辑模板（对齐 ReqAddNotifyTemplateDto / ReqUpdateNotifyTemplateDto，编辑时带 id）
  public static class ReqSaveTemplate {
    private Integer id;
    private String name;
    private String code;
    private String nickname;
    private String content;
    private String type;
    private String status;
    private String remark;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getNickname() { return nickname; }
    public void setNickname(String v) { this.nickname = v; }

    public String getContent() { return content; }
    public void setContent(String v) { this.content = v; }

    public String getType() { return type; }
    public void setType(String v) { this.type = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 分页查询模板（对齐 ReqNotifyTemplateListDto）
  public static class ReqTemplateList extends PageQuery {
    private String name;
    private String code;
    private String status;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 我的消息分页（对齐 ReqMyMessageListDto）
  public static class ReqMyMessageList extends PageQuery {
    private String readStatus;

    public String getReadStatus() { return readStatus; }
    public void setReadStatus(String v) { this.readStatus = v; }
  }

  // 标记已读（对齐 ReqReadDto）
  public static class ReqRead {
    private List<Integer> ids;

    public List<Integer> getIds() { return ids; }
    public void setIds(List<Integer> v) { this.ids = v; }
  }

  // 按模板发送站内信（测试/手动，对齐 ReqSendNotifyDto）
  public static class ReqSendNotify {
    private String templateCode;
    private Integer userId;
    private Map<String, Object> params;

    public String getTemplateCode() { return templateCode; }
    public void setTemplateCode(String v) { this.templateCode = v; }

    public Integer getUserId() { return userId; }
    public void setUserId(Integer v) { this.userId = v; }

    public Map<String, Object> getParams() { return params; }
    public void setParams(Map<String, Object> v) { this.params = v; }
  }
}
