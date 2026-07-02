package com.qadmin.modules.system.dept;

import java.time.LocalDateTime;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.TenantContext;
import com.qadmin.common.TreeUtil;
import com.qadmin.modules.system.dept.dto.DeptDto;
import com.qadmin.modules.system.dept.entity.Dept;
import com.qadmin.modules.system.dept.mapper.DeptMapper;
import com.qadmin.modules.system.role.mapper.RoleMapper;
import org.springframework.stereotype.Service;

// 部门领域服务（对齐 NestJS dept.service.ts）。租户隔离由 MyBatis-Plus 插件横切
@Service
public class DeptService {

  private final DeptMapper deptMapper;
  // 用于跨租户校验：role 受租户过滤，外租户 roleId selectById 返 null
  private final RoleMapper roleMapper;

  public DeptService(DeptMapper deptMapper, RoleMapper roleMapper) {
    this.deptMapper = deptMapper;
    this.roleMapper = roleMapper;
  }

  // 通过 id 查（受租户过滤）
  public Dept findById(Integer deptId) {
    return deptMapper.selectById(deptId);
  }

  // 列表（对齐 list，返回扁平行带 parentId）
  public List<Map<String, Object>> list(DeptDto.ReqDeptList query) {
    QueryWrapper<Dept> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0");
    if (query.getDeptName() != null && !query.getDeptName().isEmpty()) qw.like("dept_name", query.getDeptName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("order_num").orderByAsc("create_time");
    List<Dept> depts = deptMapper.selectList(qw);
    List<Map<String, Object>> rows = new ArrayList<>();
    for (Dept d : depts) rows.add(toListRow(d));
    return rows;
  }

  private Map<String, Object> toListRow(Dept d) {
    Map<String, Object> row = new LinkedHashMap<>();
    row.put("deptId", d.getDeptId());
    row.put("createTime", d.getCreateTime());
    row.put("deptName", d.getDeptName());
    row.put("orderNum", d.getOrderNum());
    row.put("status", d.getStatus());
    row.put("parentId", d.getParentId() == null ? 0 : d.getParentId());
    return row;
  }

  // 通过 id 查原始数据（对齐 findRawById，带 leader/phone/email）
  public Map<String, Object> findRawById(Integer deptId) {
    Dept d = deptMapper.selectById(deptId);
    if (d == null) return null;
    Map<String, Object> row = toListRow(d);
    row.put("leader", d.getLeader());
    row.put("phone", d.getPhone());
    row.put("email", d.getEmail());
    return row;
  }

  // 查询除自己及子树外的部门（对齐 outList）
  public List<Map<String, Object>> outList(Integer deptId) {
    QueryWrapper<Dept> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0");
    qw.apply("CONCAT('.', mpath) NOT LIKE {0}", "%." + deptId + ".%");
    List<Dept> depts = deptMapper.selectList(qw);
    List<Map<String, Object>> rows = new ArrayList<>();
    for (Dept d : depts) rows.add(toListRow(d));
    return rows;
  }

  // 部门树结构（对齐 treeselect，id/label/parentId/children）
  public List<Map<String, Object>> treeselect() {
    QueryWrapper<Dept> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0");
    return buildTree(deptMapper.selectList(qw));
  }

  // 部门树结构（按数据权限，对齐 treeselectByOrg）
  // createBy 自连接：innerJoin(User,'user','dept.createBy = user.userName')，dataScope 片段嵌入 EXISTS
  // dept 列用外层 dept.dept_id 关联，user 列用创建者 user.user_id；dataScopeSql 传 null/空不限
  public List<Map<String, Object>> treeselectByOrg(String dataScopeSql) {
    QueryWrapper<Dept> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0");
    String exists = "SELECT 1 FROM sys_user cu WHERE cu.user_name = sys_dept.create_by";
    if (dataScopeSql != null && !dataScopeSql.isEmpty()) exists += " AND " + dataScopeSql;
    qw.exists(exists);
    return buildTree(deptMapper.selectList(qw));
  }

  // 扁平部门 → {id,label,parentId,children} 树
  private List<Map<String, Object>> buildTree(List<Dept> depts) {
    List<Map<String, Object>> flat = new ArrayList<>();
    for (Dept d : depts) {
      Map<String, Object> node = new LinkedHashMap<>();
      node.put("id", d.getDeptId());
      node.put("label", d.getDeptName());
      node.put("parentId", d.getParentId());
      flat.add(node);
    }
    return TreeUtil.handleTree(flat, "id", "parentId", "children");
  }

  // 角色已勾选部门 id（对齐 getCheckedKeys）
  // 跨租户防护：先用受租户过滤的 selectById 校验角色属当前租户，外租户 roleId 返空
  // （避免依赖租户插件改写裸 @Select；防越权读取外租户 dept_id）
  public List<Integer> getCheckedKeys(Integer roleId) {
    if (roleMapper.selectById(roleId) == null) return new ArrayList<>();
    return deptMapper.selectCheckedDeptIds(roleId);
  }

  // 通过 id 查子部门（删除前校验）
  public List<Dept> findChildrenByParentId(Integer parentId) {
    QueryWrapper<Dept> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0").eq("parent_dept_id", parentId);
    return deptMapper.selectList(qw);
  }

  // 通过 id 数组查（受租户过滤，role 数据权限分配用）
  public List<Dept> listByIdArr(List<Integer> deptIds) {
    if (deptIds == null || deptIds.isEmpty()) return new ArrayList<>();
    QueryWrapper<Dept> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0").in("dept_id", deptIds);
    return deptMapper.selectList(qw);
  }

  // 通过 id 数组查，只取最后一级（剔除其 mpath 被同集合其他部门包含的祖先节点，对齐 listByIdArrFilter）
  // 父子联动(deptCheckStrictly)分配数据权限时只存叶子部门，与 NestJS not exists 子查询等价
  public List<Dept> listByIdArrFilter(List<Integer> deptIds) {
    if (deptIds == null || deptIds.isEmpty()) return new ArrayList<>();
    List<Dept> all = listByIdArr(deptIds);
    List<Dept> leaves = new ArrayList<>();
    for (Dept dept : all) {
      boolean isAncestor = false;
      for (Dept other : all) {
        if (!dept.getDeptId().equals(other.getDeptId())
            && other.getMpath() != null
            && ("." + other.getMpath()).contains("." + dept.getDeptId() + ".")) {
          isAncestor = true;
          break;
        }
      }
      if (!isAncestor) leaves.add(dept);
    }
    return leaves;
  }

  // 新增或编辑部门（对齐 addOrUpdate），维护 mpath
  public void addOrUpdate(DeptDto.ReqSaveDept dto, String userName) {
    Dept dept = new Dept();
    dept.setDeptName(dto.getDeptName());
    dept.setOrderNum(dto.getOrderNum());
    dept.setLeader(dto.getLeader());
    dept.setPhone(dto.getPhone());
    dept.setEmail(dto.getEmail());
    dept.setStatus(dto.getStatus());
    dept.setRemark(dto.getRemark());
    Integer parentId = dto.getParentId();
    dept.setParentId(parentId == null ? null : (parentId == 0 ? null : parentId));

    String parentMpath = "";
    Integer tenantId = TenantContext.get();
    if (parentId != null && parentId != 0) {
      Dept parent = deptMapper.selectById(parentId);
      if (parent == null) throw new ApiException("父部门不存在或不属于当前租户");
      parentMpath = parent.getMpath() == null ? "" : parent.getMpath();
    }

    if (dto.getDeptId() != null) {
      Dept exist = deptMapper.selectById(dto.getDeptId());
      if (exist == null) throw new ApiException("部门不存在或不属于当前租户");
      dept.setDeptId(dto.getDeptId());
      dept.setTenantId(exist.getTenantId());
      dept.setMpath(parentMpath + dto.getDeptId() + ".");
      dept.setUpdateBy(userName);
      dept.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
      deptMapper.updateById(dept);
    } else {
      dept.setTenantId(tenantId == null ? 0 : tenantId);
      dept.setCreateBy(userName);
      dept.setUpdateBy(userName);
      deptMapper.insert(dept);
      dept.setMpath(parentMpath + dept.getDeptId() + ".");
      deptMapper.updateById(dept);
    }
  }

  // 删除部门（软删，对齐 delete）
  public void delete(Integer deptId, String userName) {
    Dept dept = new Dept();
    dept.setDeptId(deptId);
    dept.setUpdateBy(userName);
    dept.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    // @TableLogic 软删，updateBy 单独更，再逻辑删
    deptMapper.updateById(dept);
    deptMapper.deleteById(deptId);
  }
}
