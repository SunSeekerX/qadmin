package com.qadmin.biz.nav.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 导航网站实体（对齐 NestJS biz/nav website.entity.ts，表 biz_nav_website，主键列 id，物理删）
// categoryId 在 init.sql 中是驼峰列名，必须 @TableField 显式
@TableName("biz_nav_website")
public class Website extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("name")
  private String name;

  @TableField("description")
  private String description;

  @TableField("url")
  private String url;

  // 图标背景色（可空）
  @TableField("color")
  private String color;

  @TableField("sort")
  private Integer sort;

  // 所属分类 ID（驼峰列名）
  @TableField("categoryId")
  private Integer categoryId;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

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
}
