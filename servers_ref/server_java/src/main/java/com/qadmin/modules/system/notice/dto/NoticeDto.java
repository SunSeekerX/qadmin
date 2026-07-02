package com.qadmin.modules.system.notice.dto;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.Size;

// 通知公告模块 DTO 集中文件（对齐 NestJS notice/dto/req-notice.dto.ts）
public class NoticeDto {

  private NoticeDto() {}

  // 新增/编辑公告（对齐 ReqAddNoticeDto，编辑时带 noticeId）
  public static class ReqSaveNotice {
    private Integer noticeId;
    @Size(max = 50)
    private String noticeTitle;
    private String noticeType;
    private String noticeContent;
    private String status;
    private String remark;

    public Integer getNoticeId() { return noticeId; }
    public void setNoticeId(Integer v) { this.noticeId = v; }

    public String getNoticeTitle() { return noticeTitle; }
    public void setNoticeTitle(String v) { this.noticeTitle = v; }

    public String getNoticeType() { return noticeType; }
    public void setNoticeType(String v) { this.noticeType = v; }

    public String getNoticeContent() { return noticeContent; }
    public void setNoticeContent(String v) { this.noticeContent = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 查询公告列表（对齐 ReqNoeiceList）
  public static class ReqNoticeList extends PageQuery {
    private String noticeTitle;
    private String createBy;
    private String noticeType;

    public String getNoticeTitle() { return noticeTitle; }
    public void setNoticeTitle(String v) { this.noticeTitle = v; }

    public String getCreateBy() { return createBy; }
    public void setCreateBy(String v) { this.createBy = v; }

    public String getNoticeType() { return noticeType; }
    public void setNoticeType(String v) { this.noticeType = v; }
  }
}
