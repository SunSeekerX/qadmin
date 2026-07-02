package com.qadmin.modules.system.tenant.dto;

import java.time.LocalDateTime;
import java.util.List;

import com.qadmin.common.PageQuery;

// 租户 + 套餐模块 DTO 集中文件（对齐 NestJS tenant.dto.ts）
public class TenantDto {

  private TenantDto() {}

  // ========== 租户 ==========

  // 新增租户（对齐 ReqAddTenantDto：租户字段 + 管理员账号/密码）
  public static class ReqAddTenant {
    private String name;
    private String contactName;
    private String contactMobile;
    private String website;
    private String status;
    private Integer packageId;
    private LocalDateTime expireTime;
    private Integer accountCount;
    // 管理员账号
    private String username;
    // 管理员密码
    private String password;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getContactName() { return contactName; }
    public void setContactName(String v) { this.contactName = v; }

    public String getContactMobile() { return contactMobile; }
    public void setContactMobile(String v) { this.contactMobile = v; }

    public String getWebsite() { return website; }
    public void setWebsite(String v) { this.website = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public Integer getPackageId() { return packageId; }
    public void setPackageId(Integer v) { this.packageId = v; }

    public LocalDateTime getExpireTime() { return expireTime; }
    public void setExpireTime(LocalDateTime v) { this.expireTime = v; }

    public Integer getAccountCount() { return accountCount; }
    public void setAccountCount(Integer v) { this.accountCount = v; }

    public String getUsername() { return username; }
    public void setUsername(String v) { this.username = v; }

    public String getPassword() { return password; }
    public void setPassword(String v) { this.password = v; }
  }

  // 编辑租户（对齐 ReqUpdateTenantDto，带 tenantId）
  public static class ReqUpdateTenant extends ReqAddTenant {
    private Integer tenantId;

    public Integer getTenantId() { return tenantId; }
    public void setTenantId(Integer v) { this.tenantId = v; }
  }

  // 租户自助注册（公开，无需登录；图形验证码防滥用）
  public static class ReqRegisterTenant {
    private String uuid;
    private String code;
    private String name;
    private String contactName;
    private String contactMobile;
    private String username;
    private String password;

    public String getUuid() { return uuid; }
    public void setUuid(String v) { this.uuid = v; }

    public String getCode() { return code; }
    public void setCode(String v) { this.code = v; }

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getContactName() { return contactName; }
    public void setContactName(String v) { this.contactName = v; }

    public String getContactMobile() { return contactMobile; }
    public void setContactMobile(String v) { this.contactMobile = v; }

    public String getUsername() { return username; }
    public void setUsername(String v) { this.username = v; }

    public String getPassword() { return password; }
    public void setPassword(String v) { this.password = v; }
  }

  // 分页查询租户（对齐 ReqTenantListDto）
  public static class ReqTenantList extends PageQuery {
    private String name;
    private String status;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // ========== 租户套餐 ==========

  // 新增套餐（对齐 ReqAddPackageDto）
  public static class ReqAddPackage {
    private String name;
    private String status;
    private List<Integer> menuIds;
    private String remark;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public List<Integer> getMenuIds() { return menuIds; }
    public void setMenuIds(List<Integer> v) { this.menuIds = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 编辑套餐（对齐 ReqUpdatePackageDto，带 packageId）
  public static class ReqUpdatePackage extends ReqAddPackage {
    private Integer packageId;

    public Integer getPackageId() { return packageId; }
    public void setPackageId(Integer v) { this.packageId = v; }
  }

  // 分页查询套餐（对齐 ReqPackageListDto）
  public static class ReqPackageList extends PageQuery {
    private String name;
    private String status;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }
}
