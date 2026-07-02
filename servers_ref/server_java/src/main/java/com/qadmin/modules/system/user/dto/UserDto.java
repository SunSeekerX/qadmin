package com.qadmin.modules.system.user.dto;

import java.util.List;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.NotBlank;

// 用户模块 DTO 集中文件（对齐 NestJS user/dto）
public class UserDto {

  private UserDto() {}

  // 分页查询（对齐 ReqUserListDto），含部门/状态/手机号/时间区间
  public static class ReqUserList extends PageQuery {
    private String userName;
    private String phonenumber;
    private String status;
    private Integer deptId;
    private String beginTime;
    private String endTime;

    public String getUserName() { return userName; }
    public void setUserName(String v) { this.userName = v; }

    public String getPhonenumber() { return phonenumber; }
    public void setPhonenumber(String v) { this.phonenumber = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public Integer getDeptId() { return deptId; }
    public void setDeptId(Integer v) { this.deptId = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }

  // 新增用户（对齐 ReqAddUserDto）：用户字段 + deptId + postIds/roleIds
  public static class ReqAddUser {
    @NotBlank
    private String userName;
    @NotBlank
    private String nickName;
    private String password;
    private String userType;
    private String email;
    private String phonenumber;
    private String sex;
    private String avatar;
    private String status;
    private String remark;
    private Integer deptId;
    private List<Integer> postIds;
    private List<Integer> roleIds;

    public String getUserName() { return userName; }
    public void setUserName(String v) { this.userName = v; }

    public String getNickName() { return nickName; }
    public void setNickName(String v) { this.nickName = v; }

    public String getPassword() { return password; }
    public void setPassword(String v) { this.password = v; }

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

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }

    public Integer getDeptId() { return deptId; }
    public void setDeptId(Integer v) { this.deptId = v; }

    public List<Integer> getPostIds() { return postIds; }
    public void setPostIds(List<Integer> v) { this.postIds = v; }

    public List<Integer> getRoleIds() { return roleIds; }
    public void setRoleIds(List<Integer> v) { this.roleIds = v; }
  }

  // 编辑用户（对齐 ReqUpdateUserDto）：含 userId，无 password
  public static class ReqUpdateUser {
    private Integer userId;
    private String userName;
    private String nickName;
    private String userType;
    private String email;
    private String phonenumber;
    private String sex;
    private String avatar;
    private String status;
    private String remark;
    private Integer deptId;
    private List<Integer> postIds;
    private List<Integer> roleIds;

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

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }

    public Integer getDeptId() { return deptId; }
    public void setDeptId(Integer v) { this.deptId = v; }

    public List<Integer> getPostIds() { return postIds; }
    public void setPostIds(List<Integer> v) { this.postIds = v; }

    public List<Integer> getRoleIds() { return roleIds; }
    public void setRoleIds(List<Integer> v) { this.roleIds = v; }
  }

  // 重置密码（对齐 ReqResetPwdDto）
  public static class ReqResetPwd {
    private Integer userId;
    private String password;

    public Integer getUserId() { return userId; }
    public void setUserId(Integer v) { this.userId = v; }

    public String getPassword() { return password; }
    public void setPassword(String v) { this.password = v; }
  }

  // 分配角色（对齐 ReqUpdateAuthRoleDto）：roleIds 是逗号串
  public static class ReqUpdateAuthRole {
    private Integer userId;
    private String roleIds;

    public Integer getUserId() { return userId; }
    public void setUserId(Integer v) { this.userId = v; }

    public String getRoleIds() { return roleIds; }
    public void setRoleIds(String v) { this.roleIds = v; }
  }

  // 改状态（对齐 ReqChangeStatusDto）
  public static class ReqChangeStatus {
    private Integer userId;
    private String status;

    public Integer getUserId() { return userId; }
    public void setUserId(Integer v) { this.userId = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 改个人资料（对齐 ReqUpdataSelfDto）
  public static class ReqUpdateSelf {
    private String nickName;
    private String phonenumber;
    private String email;
    private String sex;
    private String avatar;

    public String getNickName() { return nickName; }
    public void setNickName(String v) { this.nickName = v; }

    public String getPhonenumber() { return phonenumber; }
    public void setPhonenumber(String v) { this.phonenumber = v; }

    public String getEmail() { return email; }
    public void setEmail(String v) { this.email = v; }

    public String getSex() { return sex; }
    public void setSex(String v) { this.sex = v; }

    public String getAvatar() { return avatar; }
    public void setAvatar(String v) { this.avatar = v; }
  }

  // 改个人密码（对齐 ReqUpdateSelfPwd）
  public static class ReqUpdateSelfPwd {
    private String oldPassword;
    private String newPassword;

    public String getOldPassword() { return oldPassword; }
    public void setOldPassword(String v) { this.oldPassword = v; }

    public String getNewPassword() { return newPassword; }
    public void setNewPassword(String v) { this.newPassword = v; }
  }

  // 保存分页偏好（对齐 ReqUpdatePaginationPrefDto）：位置 key + pageSize
  public static class ReqUpdatePaginationPref {
    private String key;
    private Integer size;

    public String getKey() { return key; }
    public void setKey(String v) { this.key = v; }

    public Integer getSize() { return size; }
    public void setSize(Integer v) { this.size = v; }
  }
}
