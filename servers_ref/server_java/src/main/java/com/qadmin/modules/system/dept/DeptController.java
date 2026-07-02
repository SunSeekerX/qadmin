package com.qadmin.modules.system.dept;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.DataScopeHelper;
import com.qadmin.common.anno.DataScope;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.dept.dto.DeptDto;
import com.qadmin.modules.system.dept.entity.Dept;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 部门管理控制器（对齐 NestJS dept.controller.ts + server_go /system/dept）
@RestController
@RequestMapping("system/dept")
public class DeptController {

  private final DeptService deptService;
  private final DataScopeHelper dataScopeHelper;

  public DeptController(DeptService deptService, DataScopeHelper dataScopeHelper) {
    this.deptService = deptService;
    this.dataScopeHelper = dataScopeHelper;
  }

  // 部门列表
  @GetMapping("/list")
  @RequiresPermissions("system:dept:query")
  public DataObj<List<Map<String, Object>>> list(@ModelAttribute DeptDto.ReqDeptList query) {
    return DataObj.create(deptService.list(query));
  }

  // 部门树结构（按数据权限：createBy 自连接 + dataScope SQL，对齐 treeselectByOrg）
  // deptAlias='sys_dept'(部门本身 sys_dept.dept_id) + userAlias='cu'(部门创建者 user_id)；片段嵌入 cu 自连接 EXISTS
  @GetMapping("/treeselect")
  @DataScope(deptAlias = "dept", userAlias = "cu")
  @RequiresPermissions({"system:dept:query", "system:user:add", "system:user:edit"})
  public DataObj<List<Map<String, Object>>> treeselect() {
    String dataScopeSql = dataScopeHelper.buildDeptScopeSql(AuthHolder.get(), "sys_dept.dept_id", "cu.user_id");
    return DataObj.create(deptService.treeselectByOrg(dataScopeSql));
  }

  // 查询除自己及子树外的部门
  @GetMapping("/list/exclude/{deptId}")
  @RequiresPermissions("system:dept:query")
  public DataObj<List<Map<String, Object>>> outList(@PathVariable Integer deptId) {
    return DataObj.create(deptService.outList(deptId));
  }

  // 角色已勾选部门树（roleDeptTreeselect）。角色数据权限对话框调用，按 role:query 或 dept:query 放行
  @GetMapping("/roleDeptTreeselect/{roleId}")
  @RequiresPermissions({"system:role:query", "system:dept:query"})
  public Map<String, Object> roleDeptTreeselect(@PathVariable Integer roleId) {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("depts", deptService.treeselect());
    result.put("checkedKeys", deptService.getCheckedKeys(roleId));
    return result;
  }

  // 新增部门
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:dept:add")
  public Object add(@RequestBody DeptDto.ReqSaveDept dto) {
    dto.setDeptId(null);
    deptService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑部门
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:dept:edit")
  public Object update(@RequestBody DeptDto.ReqSaveDept dto) {
    deptService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除部门（有子部门则拒绝）
  @DeleteMapping("/{deptId}")
  @RequiresPermissions("system:dept:remove")
  public Object delete(@PathVariable Integer deptId) {
    List<Dept> children = deptService.findChildrenByParentId(deptId);
    if (children != null && !children.isEmpty()) throw new ApiException("该部门下还存在其他部门，无法删除");
    deptService.delete(deptId, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 通过 id 查部门（编辑回显）。须声明在固定路径之后
  @GetMapping("/{deptId}")
  @RequiresPermissions("system:dept:query")
  public DataObj<Map<String, Object>> one(@PathVariable Integer deptId) {
    return DataObj.create(deptService.findRawById(deptId));
  }
}
