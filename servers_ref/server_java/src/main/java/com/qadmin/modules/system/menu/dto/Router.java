package com.qadmin.modules.system.menu.dto;

import java.util.List;

import com.fasterxml.jackson.annotation.JsonInclude;

// 前端路由节点（对齐 NestJS res-menu.dto.ts Router）。null 字段不序列化，匹配 NestJS 可选字段语义
@JsonInclude(JsonInclude.Include.NON_NULL)
public class Router {

  private String name;
  private String path;
  private Boolean hidden;
  private String redirect;
  private String component;
  private Boolean alwaysShow;
  private Meta meta;
  private List<Router> children;

  // 路由元信息
  @JsonInclude(JsonInclude.Include.NON_NULL)
  public static class Meta {
    private String title;
    private String icon;
    private Boolean noCache;
    private String link;

    public Meta(String title, String icon, Boolean noCache, String link) {
      this.title = title;
      this.icon = icon;
      this.noCache = noCache;
      this.link = link;
    }

    public String getTitle() { return title; }
    public String getIcon() { return icon; }
    public Boolean getNoCache() { return noCache; }
    public String getLink() { return link; }
  }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getPath() { return path; }
  public void setPath(String v) { this.path = v; }

  public Boolean getHidden() { return hidden; }
  public void setHidden(Boolean v) { this.hidden = v; }

  public String getRedirect() { return redirect; }
  public void setRedirect(String v) { this.redirect = v; }

  public String getComponent() { return component; }
  public void setComponent(String v) { this.component = v; }

  public Boolean getAlwaysShow() { return alwaysShow; }
  public void setAlwaysShow(Boolean v) { this.alwaysShow = v; }

  public Meta getMeta() { return meta; }
  public void setMeta(Meta v) { this.meta = v; }

  public List<Router> getChildren() { return children; }
  public void setChildren(List<Router> v) { this.children = v; }
}
