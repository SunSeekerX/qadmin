package com.qadmin.biz.nav.dto;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;
import jakarta.validation.constraints.Pattern;
import jakarta.validation.constraints.Size;

// 导航模块 DTO 集中文件（对齐 NestJS biz/nav dto/category.dto.ts + website.dto.ts）
public class NavDto {

  private NavDto() {}

  // 新增分类（对齐 CreateCategoryDto）
  public static class CreateCategory {
    @NotBlank(message = "分类名称不能为空")
    @Size(min = 2, max = 50, message = "分类名称长度必须在2-50个字符之间")
    private String name;
    private Integer sort;
    private String remark;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public Integer getSort() { return sort; }
    public void setSort(Integer v) { this.sort = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 编辑分类（对齐 UpdateCategoryDto，name/sort/remark 可选）
  public static class UpdateCategory {
    @Size(min = 2, max = 50, message = "分类名称长度必须在2-50个字符之间")
    private String name;
    private Integer sort;
    private String remark;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public Integer getSort() { return sort; }
    public void setSort(Integer v) { this.sort = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 新增网站（对齐 CreateWebsiteDto）
  public static class CreateWebsite {
    @NotBlank(message = "网站名称不能为空")
    @Size(min = 2, max = 100, message = "网站名称长度必须在2-100个字符之间")
    private String name;

    @Size(min = 2, max = 200, message = "网站描述长度必须在2-200个字符之间")
    private String description;

    @NotBlank(message = "网站链接不能为空")
    @Pattern(regexp = "^(?:(?:https?|ftp)://)?(?:(?:[^\\s<>@/]+)@)?(?:(?:\\d{1,3}(?:\\.\\d{1,3}){3})|(?=.{1,253}$)(?:[A-Za-z0-9\\u00A1-\\uFFFF](?:[A-Za-z0-9\\u00A1-\\uFFFF-]{0,61}[A-Za-z0-9\\u00A1-\\uFFFF])?\\.)+[A-Za-z\\u00A1-\\uFFFF-]{2,63})(?::\\d{1,5})?(?:[/?#].*)?$",
        message = "请输入有效的URL地址")
    private String url;

    @Size(min = 7, max = 7, message = "颜色代码长度必须为7个字符")
    @Pattern(regexp = "^#[0-9A-Fa-f]{6}$", message = "颜色代码格式不正确，例如: #FF0000")
    private String color;
    private Integer sort;

    @NotNull(message = "分类ID不能为空")
    private Integer categoryId;
    private String remark;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getDescription() { return description; }
    public void setDescription(String v) { this.description = v; }

    public String getUrl() { return url; }
    public void setUrl(String v) { this.url = v; }

    public String getColor() { return color; }
    public void setColor(String v) { this.color = v; }

    public Integer getSort() { return sort; }
    public void setSort(Integer v) { this.sort = v; }

    public Integer getCategoryId() { return categoryId; }
    public void setCategoryId(Integer v) { this.categoryId = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 编辑网站（对齐 UpdateWebsiteDto，全部可选）
  public static class UpdateWebsite {
    @Size(min = 2, max = 100, message = "网站名称长度必须在2-100个字符之间")
    private String name;

    @Size(min = 0, max = 200, message = "网站描述长度必须在2-200个字符之间")
    private String description;

    @Pattern(regexp = "^(?:(?:https?|ftp)://)?(?:(?:[^\\s<>@/]+)@)?(?:(?:\\d{1,3}(?:\\.\\d{1,3}){3})|(?=.{1,253}$)(?:[A-Za-z0-9\\u00A1-\\uFFFF](?:[A-Za-z0-9\\u00A1-\\uFFFF-]{0,61}[A-Za-z0-9\\u00A1-\\uFFFF])?\\.)+[A-Za-z\\u00A1-\\uFFFF-]{2,63})(?::\\d{1,5})?(?:[/?#].*)?$",
        message = "请输入有效的URL地址")
    private String url;

    @Size(min = 7, max = 7, message = "颜色代码长度必须为7个字符")
    @Pattern(regexp = "^#[0-9A-Fa-f]{6}$", message = "颜色代码格式不正确，例如: #FF0000")
    private String color;
    private Integer sort;
    private Integer categoryId;
    private String remark;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getDescription() { return description; }
    public void setDescription(String v) { this.description = v; }

    public String getUrl() { return url; }
    public void setUrl(String v) { this.url = v; }

    public String getColor() { return color; }
    public void setColor(String v) { this.color = v; }

    public Integer getSort() { return sort; }
    public void setSort(Integer v) { this.sort = v; }

    public Integer getCategoryId() { return categoryId; }
    public void setCategoryId(Integer v) { this.categoryId = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 更新排序请求体（对齐 updateSort 的 body.sort）
  public static class UpdateSort {
    private Integer sort;

    public Integer getSort() { return sort; }
    public void setSort(Integer v) { this.sort = v; }
  }
}
