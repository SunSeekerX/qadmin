package com.qadmin.modules.system.menu.entity;

import java.util.List;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 菜单实体（对齐 NestJS menu.entity.ts，表名 sys_menu，物理删，materialized-path 用 mpath 列）
@TableName("sys_menu")
public class Menu extends BaseEntity {

  @TableId(value = "menu_id", type = IdType.AUTO)
  private Integer menuId;

  @TableField("menu_name")
  private String menuName;

  @TableField("order_num")
  private Integer orderNum;

  @TableField("path")
  private String path;

  @TableField("component")
  private String component;

  @TableField("query")
  private String query;

  @TableField("is_frame")
  private Integer isFrame;

  @TableField("is_cache")
  private Integer isCache;

  @TableField("menu_type")
  private String menuType;

  @TableField("visible")
  private String visible;

  @TableField("status")
  private String status;

  @TableField("perms")
  private String perms;

  @TableField("icon")
  private String icon;

  // materialized-path 物化路径，如 "1.4."
  @TableField("mpath")
  private String mpath;

  // 父菜单 id（init.sql 列名 parent_menu_id，必须显式）
  @TableField("parent_menu_id")
  private Integer parentId;

  // 非 DB 列：build 路由树时挂子节点
  @TableField(exist = false)
  private List<Menu> children;

  public Integer getMenuId() { return menuId; }
  public void setMenuId(Integer v) { this.menuId = v; }

  public String getMenuName() { return menuName; }
  public void setMenuName(String v) { this.menuName = v; }

  public Integer getOrderNum() { return orderNum; }
  public void setOrderNum(Integer v) { this.orderNum = v; }

  public String getPath() { return path; }
  public void setPath(String v) { this.path = v; }

  public String getComponent() { return component; }
  public void setComponent(String v) { this.component = v; }

  public String getQuery() { return query; }
  public void setQuery(String v) { this.query = v; }

  public Integer getIsFrame() { return isFrame; }
  public void setIsFrame(Integer v) { this.isFrame = v; }

  public Integer getIsCache() { return isCache; }
  public void setIsCache(Integer v) { this.isCache = v; }

  public String getMenuType() { return menuType; }
  public void setMenuType(String v) { this.menuType = v; }

  public String getVisible() { return visible; }
  public void setVisible(String v) { this.visible = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getPerms() { return perms; }
  public void setPerms(String v) { this.perms = v; }

  public String getIcon() { return icon; }
  public void setIcon(String v) { this.icon = v; }

  public String getMpath() { return mpath; }
  public void setMpath(String v) { this.mpath = v; }

  public Integer getParentId() { return parentId; }
  public void setParentId(Integer v) { this.parentId = v; }

  public List<Menu> getChildren() { return children; }
  public void setChildren(List<Menu> v) { this.children = v; }
}
