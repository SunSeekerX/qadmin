package com.qadmin.modules.system.uipref.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 后台用户界面偏好实体（对齐 NestJS sys-ui-pref.entity.ts）
// [人工决策-2026-06-11 17:31:00] 纯管理后台无用户侧，偏好只用单一表 sys_ui_pref，user_id 唯一，按位置 key 记忆分页 pageSize
// 不继承 TenantBaseEntity：user_id 全局唯一且只按当前登录用户读写，无跨租户列表查询；后期表 sys_ 前缀
@TableName("sys_ui_pref")
public class SysUiPref extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("user_id")
  private Integer userId;

  @TableField("pagination")
  private String pagination;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getUserId() { return userId; }
  public void setUserId(Integer v) { this.userId = v; }

  public String getPagination() { return pagination; }
  public void setPagination(String v) { this.pagination = v; }
}
