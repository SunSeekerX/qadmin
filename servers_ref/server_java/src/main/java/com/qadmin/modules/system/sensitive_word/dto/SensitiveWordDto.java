package com.qadmin.modules.system.sensitive_word.dto;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.Size;

// 敏感词模块 DTO 集中文件（对齐 NestJS sensitive_word.dto.ts）
public class SensitiveWordDto {

  private SensitiveWordDto() {}

  // 新增/编辑敏感词（编辑时带 id；对齐 ReqAddSensitiveWordDto / ReqUpdateSensitiveWordDto）
  public static class ReqSaveSensitiveWord {
    private Integer id;
    @Size(max = 64)
    private String word;
    private String status;
    private String remark;

    public Integer getId() { return id; }
    public void setId(Integer v) { this.id = v; }

    public String getWord() { return word; }
    public void setWord(String v) { this.word = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 分页查询（对齐 ReqSensitiveWordListDto）
  public static class ReqSensitiveWordList extends PageQuery {
    private String word;
    private String status;

    public String getWord() { return word; }
    public void setWord(String v) { this.word = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 检测文本（对齐 ReqSensitiveTestDto）
  public static class ReqSensitiveTest {
    private String text;

    public String getText() { return text; }
    public void setText(String v) { this.text = v; }
  }
}
