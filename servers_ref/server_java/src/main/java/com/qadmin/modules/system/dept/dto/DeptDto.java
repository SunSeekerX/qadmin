package com.qadmin.modules.system.dept.dto;

// 部门模块 DTO 集中文件（对齐 NestJS dept/dto）
public class DeptDto {

  private DeptDto() {}

  // 列表查询（对齐 ReqDeptListDto，无分页）
  public static class ReqDeptList {
    private String deptName;
    private String status;

    public String getDeptName() { return deptName; }
    public void setDeptName(String v) { this.deptName = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }
  }

  // 新增/编辑部门（对齐 ReqAddDeptDto/ReqUpdateDept）：deptId 为空=新增
  public static class ReqSaveDept {
    private Integer deptId;
    private Integer parentId;
    private String deptName;
    private Integer orderNum;
    private String leader;
    private String phone;
    private String email;
    private String status;
    private String remark;

    public Integer getDeptId() { return deptId; }
    public void setDeptId(Integer v) { this.deptId = v; }

    public Integer getParentId() { return parentId; }
    public void setParentId(Integer v) { this.parentId = v; }

    public String getDeptName() { return deptName; }
    public void setDeptName(String v) { this.deptName = v; }

    public Integer getOrderNum() { return orderNum; }
    public void setOrderNum(Integer v) { this.orderNum = v; }

    public String getLeader() { return leader; }
    public void setLeader(String v) { this.leader = v; }

    public String getPhone() { return phone; }
    public void setPhone(String v) { this.phone = v; }

    public String getEmail() { return email; }
    public void setEmail(String v) { this.email = v; }

    public String getStatus() { return status; }
    public void setStatus(String v) { this.status = v; }

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }
}
