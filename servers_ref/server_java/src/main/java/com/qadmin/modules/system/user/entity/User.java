package com.qadmin.modules.system.user.entity;

import java.time.LocalDateTime;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableLogic;
import com.baomidou.mybatisplus.annotation.TableName;
import com.fasterxml.jackson.annotation.JsonIgnore;
import com.qadmin.common.TenantBaseEntity;

// 用户实体（对齐 NestJS user.entity.ts，表名 sys_user，软删 del_flag 0/2）
// 关联 dept/roles/posts 全程序化查中间表，不建外键不用 ORM 关系
@TableName("sys_user")
public class User extends TenantBaseEntity {

  @TableId(value = "user_id", type = IdType.AUTO)
  private Integer userId;

  @TableField("user_name")
  private String userName;

  @TableField("nick_name")
  private String nickName;

  @TableField("user_type")
  private String userType;

  @TableField("email")
  private String email;

  @TableField("phonenumber")
  private String phonenumber;

  @TableField("sex")
  private String sex;

  @TableField("avatar")
  private String avatar;

  // 密码/盐不出参（对齐 NestJS select:false + @ApiHideProperty）
  @JsonIgnore
  @TableField("password")
  private String password;

  @JsonIgnore
  @TableField("salt")
  private String salt;

  @TableField("status")
  private String status;

  @JsonIgnore
  @TableLogic(value = "0", delval = "2")
  @TableField("del_flag")
  private String delFlag;

  @TableField("login_ip")
  private String loginIp;

  @TableField("login_date")
  private LocalDateTime loginDate;

  // 关联部门 id（init.sql 列名 dept_dept_id，必须显式）
  @TableField("dept_dept_id")
  private Integer deptId;

  // 是否允许多会话登录（0否 1是）
  @TableField("allow_multi_session")
  private Integer allowMultiSession;

  // 以下为非 DB 列：程序化关联装填（不参与 MyBatis-Plus 单表映射）
  @TableField(exist = false)
  private com.qadmin.modules.system.dept.entity.Dept dept;

  @TableField(exist = false)
  private java.util.List<com.qadmin.modules.system.role.entity.Role> roles;

  @TableField(exist = false)
  private java.util.List<Integer> roleIds;

  @TableField(exist = false)
  private java.util.List<Integer> postIds;

  public Integer getUserId() { return userId; }
  public void setUserId(Integer v) { this.userId = v; }

  public String getUserName() { return userName; }
  public void setUserName(String v) { this.userName = v; }

  public String getNickName() { return nickName; }
  public void setNickName(String v) { this.nickName = v; }

  public String getUserType() { return userType; }
  public void setUserType(String v) { this.userType = v; }

  public String getEmail() { return email; }
  public void setEmail(String v) { this.email = v; }

  public String getPhonenumber() { return phonenumber; }
  public void setPhonenumber(String v) { this.phonenumber = v; }

  public String getSex() { return sex; }
  public void setSex(String v) { this.sex = v; }

  public String getAvatar() { return avatar; }
  public void setAvatar(String v) { this.avatar = v; }

  public String getPassword() { return password; }
  public void setPassword(String v) { this.password = v; }

  public String getSalt() { return salt; }
  public void setSalt(String v) { this.salt = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getDelFlag() { return delFlag; }
  public void setDelFlag(String v) { this.delFlag = v; }

  public String getLoginIp() { return loginIp; }
  public void setLoginIp(String v) { this.loginIp = v; }

  public LocalDateTime getLoginDate() { return loginDate; }
  public void setLoginDate(LocalDateTime v) { this.loginDate = v; }

  public Integer getDeptId() { return deptId; }
  public void setDeptId(Integer v) { this.deptId = v; }

  public Integer getAllowMultiSession() { return allowMultiSession; }
  public void setAllowMultiSession(Integer v) { this.allowMultiSession = v; }

  public com.qadmin.modules.system.dept.entity.Dept getDept() { return dept; }
  public void setDept(com.qadmin.modules.system.dept.entity.Dept v) { this.dept = v; }

  public java.util.List<com.qadmin.modules.system.role.entity.Role> getRoles() { return roles; }
  public void setRoles(java.util.List<com.qadmin.modules.system.role.entity.Role> v) { this.roles = v; }

  public java.util.List<Integer> getRoleIds() { return roleIds; }
  public void setRoleIds(java.util.List<Integer> v) { this.roleIds = v; }

  public java.util.List<Integer> getPostIds() { return postIds; }
  public void setPostIds(java.util.List<Integer> v) { this.postIds = v; }
}
