package com.qadmin.modules.system.role.dto;

import java.util.List;

import com.qadmin.common.PageQuery;
import jakarta.validation.constraints.Min;
import jakarta.validation.constraints.NotEmpty;
import jakarta.validation.constraints.Size;

// 角色模块 DTO 集中文件（对齐 NestJS role/dto）
public class RoleDto {

  private RoleDto() {}

  // 分页查询（对齐 ReqRoleListDto）
  public static class ReqRoleList extends PageQuery {
    private String roleName;
    private String roleKey;
    private String status;
    private String beginTime;
    private String endTime;

    public String getRoleName() { return roleName; }
    public void setRoleName(String v) { this.roleName = v; }

    public String getRoleKey() { return roleKey; }
    public void setRoleKey(String v) { this.roleKey = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getBeginTime() { return beginTime; }
    public void setBeginTime(String v) { this.beginTime = v; }

    public String getEndTime() { return endTime; }
    public void setEndTime(String v) { this.endTime = v; }
  }

  // 新增/编辑角色（对齐 ReqAddRoleDto/ReqUpdateRoleDto）：roleId 为空=新增，非空(必 >=1)=更新
  public static class ReqSaveRole {
    // 更新时 roleId 必须 >=1（对齐 NestJS @Min(1)），=0 直接 400 拒绝，不掉进新增分支；新增(POST)入口置 null 跳过校验
    @Min(1)
    private Integer roleId;
    @Size(max = 30)
    private String roleName;
    // roleKey 非空（对齐 NestJS 实体 @IsNotEmpty），空串/缺失从入口挡掉 400，防空串绕过唯一去重
    @NotEmpty
    private String roleKey;
    private Integer roleSort;
    private String status;
    private String dataScope;
    private Boolean menuCheckStrictly;
    private Boolean deptCheckStrictly;
    private String remark;
    private List<Integer> menuIds;

    public Integer getRoleId() { return roleId; }
    public void setRoleId(Integer v) { this.roleId = v; }

    public String getRoleName() { return roleName; }
    public void setRoleName(String v) { this.roleName = v; }

    public String getRoleKey() { return roleKey; }
    public void setRoleKey(String v) { this.roleKey = v; }

    public Integer getRoleSort() { return roleSort; }
    public void setRoleSort(Integer v) { this.roleSort = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getDataScope() { return dataScope; }
    public void setDataScope(String v) { this.dataScope = v; }

    public Boolean getMenuCheckStrictly() { return menuCheckStrictly; }
    public void setMenuCheckStrictly(Boolean v) { this.menuCheckStrictly = v; }

    public Boolean getDeptCheckStrictly() { return deptCheckStrictly; }
    public void setDeptCheckStrictly(Boolean v) { this.deptCheckStrictly = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }

    public List<Integer> getMenuIds() { return menuIds; }
    public void setMenuIds(List<Integer> v) { this.menuIds = v; }
  }

  // 分配数据权限（对齐 ReqDataScopeDto）
  public static class ReqDataScope {
    private Integer roleId;
    private String dataScope;
    private Boolean deptCheckStrictly;
    private List<Integer> deptIds;

    public Integer getRoleId() { return roleId; }
    public void setRoleId(Integer v) { this.roleId = v; }

    public String getDataScope() { return dataScope; }
    public void setDataScope(String v) { this.dataScope = v; }

    public Boolean getDeptCheckStrictly() { return deptCheckStrictly; }
    public void setDeptCheckStrictly(Boolean v) { this.deptCheckStrictly = v; }

    public List<Integer> getDeptIds() { return deptIds; }
    public void setDeptIds(List<Integer> v) { this.deptIds = v; }
  }

  // 改角色状态（对齐 ReqChangeStatusDto）
  public static class ReqChangeStatus {
    private Integer roleId;
    private String status;

    public Integer getRoleId() { return roleId; }
    public void setRoleId(Integer v) { this.roleId = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 角色下用户分页（对齐 ReqAllocatedListDto）
  public static class ReqAllocatedList extends PageQuery {
    private Integer roleId;
    private String userName;
    private String phonenumber;

    public Integer getRoleId() { return roleId; }
    public void setRoleId(Integer v) { this.roleId = v; }

    public String getUserName() { return userName; }
    public void setUserName(String v) { this.userName = v; }

    public String getPhonenumber() { return phonenumber; }
    public void setPhonenumber(String v) { this.phonenumber = v; }
  }

  // 单个取消授权（对齐 ReqCancelDto）
  public static class ReqCancel {
    private Integer roleId;
    private Integer userId;

    public Integer getRoleId() { return roleId; }
    public void setRoleId(Integer v) { this.roleId = v; }

    public Integer getUserId() { return userId; }
    public void setUserId(Integer v) { this.userId = v; }
  }

  // 批量授权/取消（对齐 ReqCancelAllDto）：userIds 逗号串
  public static class ReqCancelAll {
    private Integer roleId;
    private String userIds;

    public Integer getRoleId() { return roleId; }
    public void setRoleId(Integer v) { this.roleId = v; }

    public String getUserIds() { return userIds; }
    public void setUserIds(String v) { this.userIds = v; }
  }
}
