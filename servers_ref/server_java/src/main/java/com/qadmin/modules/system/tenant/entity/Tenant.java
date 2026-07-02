package com.qadmin.modules.system.tenant.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableLogic;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.BaseEntity;

// 租户实体（对齐 NestJS tenant.entity.ts，表名 sys_tenant）
// 自身不隔离：sys_tenant 不在 MybatisPlusConfig.TENANT_TABLES 中，租户插件不会给它加 tenant_id 过滤
// 软删 del_flag 0/2
@TableName("sys_tenant")
public class Tenant extends BaseEntity {

  // 系统内置租户的套餐编号标识（package_id=0 视为系统租户，禁止改/删）
  public static final int PACKAGE_ID_SYSTEM = 0;

  @TableId(value = "tenant_id", type = IdType.AUTO)
  private Integer tenantId;

  @TableField("name")
  private String name;

  @TableField("contact_name")
  private String contactName;

  @TableField("contact_mobile")
  private String contactMobile;

  // 绑定域名（按访问域名定位租户，登录免选择）
  @TableField("website")
  private String website;

  @TableField("contact_user_id")
  private Integer contactUserId;

  @TableField("status")
  private String status;

  @TableField("package_id")
  private Integer packageId;

  @TableField("expire_time")
  private LocalDateTime expireTime;

  @TableField("account_count")
  private Integer accountCount;

  @JsonIgnore
  @TableLogic(value = "0", delval = "2")
  @TableField("del_flag")
  private String delFlag;

  public Integer getTenantId() { return tenantId; }
  public void setTenantId(Integer v) { this.tenantId = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getContactName() { return contactName; }
  public void setContactName(String v) { this.contactName = v; }

  public String getContactMobile() { return contactMobile; }
  public void setContactMobile(String v) { this.contactMobile = v; }

  public String getWebsite() { return website; }
  public void setWebsite(String v) { this.website = v; }

  public Integer getContactUserId() { return contactUserId; }
  public void setContactUserId(Integer v) { this.contactUserId = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public Integer getPackageId() { return packageId; }
  public void setPackageId(Integer v) { this.packageId = v; }

  public LocalDateTime getExpireTime() { return expireTime; }
  public void setExpireTime(LocalDateTime v) { this.expireTime = v; }

  public Integer getAccountCount() { return accountCount; }
  public void setAccountCount(Integer v) { this.accountCount = v; }

  public String getDelFlag() { return delFlag; }
  public void setDelFlag(String v) { this.delFlag = v; }
}
