package com.qadmin.modules.system.role;

import java.util.ArrayList;
import java.util.List;

import java.util.LinkedHashMap;
import java.util.Map;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.i18n.I18nMessages;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.dept.DeptService;
import com.qadmin.modules.system.dict.DictService;
import com.qadmin.modules.system.role.dto.RoleDto;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.modules.system.role.excel.RoleExcelUtil;
import jakarta.servlet.http.HttpServletResponse;
import jakarta.validation.Valid;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 角色管理控制器（对齐 NestJS role.controller.ts + server_go /system/role）
@RestController
@RequestMapping("system/role")
public class RoleController {

  private final RoleService roleService;
  private final DeptService deptService;
  private final DictService dictService;

  public RoleController(RoleService roleService, DeptService deptService, DictService dictService) {
    this.roleService = roleService;
    this.deptService = deptService;
    this.dictService = dictService;
  }

  // 角色数据权限部门树（对齐 server_go sysRole /deptTree/:roleId → 同 roleDeptTreeselect）
  @GetMapping("/deptTree/{roleId}")
  @RequiresPermissions("system:role:query")
  public Map<String, Object> deptTree(@PathVariable Integer roleId) {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("depts", deptService.treeselect());
    result.put("checkedKeys", deptService.getCheckedKeys(roleId));
    return result;
  }

  // 分页查询
  @GetMapping("/list")
  @RequiresPermissions("system:role:query")
  public PageTable list(@ModelAttribute RoleDto.ReqRoleList query,
                        @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                        @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return roleService.list(query);
  }

  // 导出角色列表（xlsx，status 字典翻译）。@Keep 自写响应流（对齐 role.controller.ts export）
  @PostMapping("/export")
  @RepeatSubmit
  @RequiresPermissions("system:role:export")
  @Keep
  @OperLog(title = "角色管理", businessType = OperLog.BusinessType.EXPORT, isSaveResponseData = false)
  public void export(@ModelAttribute RoleDto.ReqRoleList query,
                     @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                     @RequestParam(value = "params[endTime]", required = false) String endTime,
                     HttpServletResponse response) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    // 导出取全量（大页）
    query.setPageNum(1L);
    query.setPageSize(10000L);
    @SuppressWarnings("unchecked")
    List<Role> rows = (List<Role>) roleService.list(query).getRows();
    RoleExcelUtil.export(response, rows, dictService.getDictDataByDictType("sys_normal_disable"));
  }

  // 新增角色
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:role:add")
  public Object add(@Valid @RequestBody RoleDto.ReqSaveRole dto) {
    dto.setRoleId(null);
    roleService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑角色
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:role:edit")
  public Object update(@Valid @RequestBody RoleDto.ReqSaveRole dto) {
    // 更新入口 roleId 必填(缺失=null 时 @Min(1) 放过，须显式挡掉)，否则会掉进新增分支误创建角色。=0 已由 @Min(1) 拦为 400
    if (dto.getRoleId() == null) throw new ApiException(I18nMessages.t("validation.isNotEmpty", java.util.Map.of("property", "roleId")), 400, "VALIDATION_FAILED");
    roleService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 分配数据权限
  @PutMapping("/dataScope")
  @RepeatSubmit
  @RequiresPermissions("system:role:edit")
  public Object dataScope(@RequestBody RoleDto.ReqDataScope dto) {
    roleService.updateDataScope(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 改角色状态
  @PutMapping("/changeStatus")
  @RepeatSubmit
  @RequiresPermissions("system:role:edit")
  public Object changeStatus(@RequestBody RoleDto.ReqChangeStatus dto) {
    roleService.changeStatus(dto.getRoleId(), dto.getStatus(), AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除角色（批量逗号串）
  @DeleteMapping("/{roleIds}")
  @RequiresPermissions("system:role:remove")
  public Object delete(@PathVariable String roleIds) {
    roleService.delete(splitIds(roleIds), AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 角色下用户分页
  @GetMapping("/authUser/allocatedList")
  @RequiresPermissions("system:role:query")
  public PageTable allocatedList(@ModelAttribute RoleDto.ReqAllocatedList query) {
    return roleService.allocatedList(query, false);
  }

  // 角色下未分配用户分页
  @GetMapping("/authUser/unallocatedList")
  @RequiresPermissions("system:role:query")
  public PageTable unallocatedList(@ModelAttribute RoleDto.ReqAllocatedList query) {
    return roleService.allocatedList(query, true);
  }

  // 单个取消用户角色授权
  @PutMapping("/authUser/cancel")
  @RepeatSubmit
  @RequiresPermissions("system:role:edit")
  public Object cancel(@RequestBody RoleDto.ReqCancel dto) {
    roleService.cancel(dto.getRoleId(), List.of(dto.getUserId()));
    return com.qadmin.common.Ok.success();
  }

  // 批量取消用户角色授权
  @PutMapping("/authUser/cancelAll")
  @RepeatSubmit
  @RequiresPermissions("system:role:edit")
  public Object cancelAll(@ModelAttribute RoleDto.ReqCancelAll dto) {
    roleService.cancel(dto.getRoleId(), splitIds(dto.getUserIds()));
    return com.qadmin.common.Ok.success();
  }

  // 给角色分配用户
  @PutMapping("/authUser/selectAll")
  @RepeatSubmit
  @RequiresPermissions("system:role:edit")
  public Object selectAll(@ModelAttribute RoleDto.ReqCancelAll dto) {
    roleService.selectAll(dto.getRoleId(), splitIds(dto.getUserIds()));
    return com.qadmin.common.Ok.success();
  }

  // 通过 id 查角色（编辑回显）。须声明在固定路径之后
  @GetMapping("/{roleId}")
  @RequiresPermissions("system:role:query")
  public DataObj<Role> one(@PathVariable Integer roleId) {
    return DataObj.create(roleService.findById(roleId));
  }

  private List<Integer> splitIds(String ids) {
    List<Integer> list = new ArrayList<>();
    if (ids == null || ids.isEmpty()) return list;
    for (String s : ids.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(Integer.valueOf(t));
    }
    return list;
  }
}
