package com.qadmin.modules.system.post.dto;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;
import jakarta.validation.constraints.Size;

// 岗位模块 DTO 集中文件（对齐 NestJS post/dto/req-post.dto.ts）
public class PostDto {

  private PostDto() {}

  // 分页查询（对齐 ReqPostListDto）：岗位编码/名称/状态
  public static class ReqPostList extends PageQuery {
    private String postCode;
    private String postName;
    private String status;

    public String getPostCode() { return postCode; }
    public void setPostCode(String v) { this.postCode = v; }

    public String getPostName() { return postName; }
    public void setPostName(String v) { this.postName = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 新增岗位（对齐 ReqAddPostDto，OmitType postId）
  public static class ReqAddPost {
    @NotBlank
    @Size(max = 64)
    private String postCode;
    @NotBlank
    @Size(max = 50)
    private String postName;
    @NotNull
    private Integer postSort;
    @NotBlank
    private String status;
    private String remark;

    public String getPostCode() { return postCode; }
    public void setPostCode(String v) { this.postCode = v; }

    public String getPostName() { return postName; }
    public void setPostName(String v) { this.postName = v; }

    public Integer getPostSort() { return postSort; }
    public void setPostSort(Integer v) { this.postSort = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 编辑岗位（对齐 update body=Post，含 postId）
  public static class ReqUpdatePost {
    @NotNull
    private Integer postId;
    @NotBlank
    @Size(max = 64)
    private String postCode;
    @NotBlank
    @Size(max = 50)
    private String postName;
    @NotNull
    private Integer postSort;
    @NotBlank
    private String status;
    private String remark;

    public Integer getPostId() { return postId; }
    public void setPostId(Integer v) { this.postId = v; }

    public String getPostCode() { return postCode; }
    public void setPostCode(String v) { this.postCode = v; }

    public String getPostName() { return postName; }
    public void setPostName(String v) { this.postName = v; }

    public Integer getPostSort() { return postSort; }
    public void setPostSort(Integer v) { this.postSort = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }
}
