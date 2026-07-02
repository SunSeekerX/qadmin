package com.qadmin.modules.system.menu.dto;

// 菜单模块 DTO 集中文件（对齐 NestJS menu/dto）
public class MenuDto {

  private MenuDto() {}

  // 列表查询（对齐 ReqMenuListDto，无分页）
  public static class ReqMenuList {
    private String menuName;
    private String status;

    public String getMenuName() { return menuName; }
    public void setMenuName(String v) { this.menuName = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 新增/编辑菜单（对齐 ReqAddMenuDto/ReqUpdateMenu）：menuId 为空=新增
  public static class ReqSaveMenu {
    private Integer menuId;
    private Integer parentId;
    private String menuName;
    private Integer orderNum;
    private String path;
    private String component;
    private String query;
    private Integer isFrame;
    private Integer isCache;
    private String menuType;
    private String visible;
    private String status;
    private String perms;
    private String icon;
    private String remark;

    public Integer getMenuId() { return menuId; }
    public void setMenuId(Integer v) { this.menuId = v; }

    public Integer getParentId() { return parentId; }
    public void setParentId(Integer v) { this.parentId = v; }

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

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }
}
