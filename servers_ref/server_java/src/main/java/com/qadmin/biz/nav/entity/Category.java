package com.qadmin.biz.nav.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 导航分类实体（对齐 NestJS biz/nav category.entity.ts，表 biz_nav_category，主键列 id，物理删）
@TableName("biz_nav_category")
public class Category extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 分类名称和图标
  @TableField("name")
  private String name;

  @TableField("sort")
  private Integer sort;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public Integer getSort() { return sort; }
  public void setSort(Integer v) { this.sort = v; }
}
