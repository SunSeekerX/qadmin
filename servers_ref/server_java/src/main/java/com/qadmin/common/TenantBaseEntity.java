package com.qadmin.common;

import com.baomidou.mybatisplus.annotation.TableField;

// 需按租户隔离的实体（user/role/dept/post/notice）继承它（对齐 NestJS tenant_base_entity.ts）
// tenant_id 默认 0 = 系统租户；隔离由 MyBatis-Plus 租户插件横切，不建外键
public class TenantBaseEntity extends BaseEntity {

  @TableField("tenant_id")
  private Integer tenantId;

  public Integer getTenantId() { return tenantId; }
  public void setTenantId(Integer v) { this.tenantId = v; }
}
