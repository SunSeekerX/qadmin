package com.qadmin.biz.isay.dto;

import com.qadmin.common.PageQuery;

// 随言模块 DTO 集中文件（对齐 NestJS biz/isay isay.dto.ts）
public class IsayDto {

  private IsayDto() {}

  // 新增随言（对齐 ReqAddIsayDto，仅 content/status，createBy/updateBy 由服务端置当前用户名）
  public static class ReqAddIsay {
    private String content;
    private String status;

    public String getContent() { return content; }
    public void setContent(String v) { this.content = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 编辑随言（对齐 ReqUpdateIsayDto，带 id，只改 content/status）
  public static class ReqUpdateIsay {
    private Integer id;
    private String content;
    private String status;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }

    public String getContent() { return content; }
    public void setContent(String v) { this.content = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 查询随言列表（对齐 ReqIsayListDto，status/keyword 过滤）
  public static class ReqIsayList extends PageQuery {
    private String status;
    private String keyword;

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getKeyword() { return keyword; }
    public void setKeyword(String v) { this.keyword = v; }
  }
}
