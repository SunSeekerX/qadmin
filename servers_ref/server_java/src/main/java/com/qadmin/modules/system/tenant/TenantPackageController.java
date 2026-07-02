package com.qadmin.modules.system.tenant;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.LoginUser;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.tenant.dto.TenantDto;
import com.qadmin.modules.system.tenant.entity.TenantPackage;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 租户套餐管理控制器（对齐 NestJS tenant_package.controller.ts，路由 system/tenant-package）
// 平台超管限定：所有端点要求当前登录用户属于系统租户(tenantId=0)
// 路由顺序：固定路径（enabled-list/list）须声明在 /{id} 通配前
@RestController
@RequestMapping("system/tenant-package")
public class TenantPackageController {

  private final TenantPackageService packageService;
  private final TenantService tenantService;

  public TenantPackageController(TenantPackageService packageService, TenantService tenantService) {
    this.packageService = packageService;
    this.tenantService = tenantService;
  }

  // 启用套餐列表，新增/编辑租户时下拉用
  @GetMapping("/enabled-list")
  public DataObj<List<TenantPackage>> enabledList() {
    requirePlatformAdmin();
    return DataObj.create(packageService.listEnabled());
  }

  // 分页查询套餐
  @GetMapping("/list")
  @RequiresPermissions("system:tenant:query")
  public PageTable list(@ModelAttribute TenantDto.ReqPackageList query) {
    requirePlatformAdmin();
    return packageService.list(query);
  }

  // 套餐详情（编辑回显）。须声明在 /list 等固定路径之后
  @GetMapping("/{id}")
  @RequiresPermissions("system:tenant:query")
  public DataObj<TenantPackage> one(@PathVariable Integer id) {
    requirePlatformAdmin();
    return DataObj.create(packageService.findById(id));
  }

  // 新增套餐
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:tenant:add")
  public Object add(@RequestBody TenantDto.ReqAddPackage dto) {
    requirePlatformAdmin();
    packageService.addPackage(dto);
    return com.qadmin.common.Ok.success();
  }

  // 编辑套餐（菜单变化时级联更新该套餐下所有租户角色权限）
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:tenant:edit")
  public Object update(@RequestBody TenantDto.ReqUpdatePackage dto) {
    requirePlatformAdmin();
    packageService.updatePackage(dto, tenantService::onPackageMenuChange);
    return com.qadmin.common.Ok.success();
  }

  // 删除套餐（批量，逗号串；删除前校验无租户在用）
  @DeleteMapping("/{ids}")
  @RequiresPermissions("system:tenant:remove")
  public Object delete(@PathVariable String ids) {
    requirePlatformAdmin();
    packageService.delete(splitIds(ids), AuthHolder.userName(), tenantService::countByPackageId);
    return com.qadmin.common.Ok.success();
  }

  // 平台超管校验（对齐 PlatformAdminGuard）
  private void requirePlatformAdmin() {
    LoginUser user = AuthHolder.get();
    if (user == null || user.getTenantId() == null || user.getTenantId() != 0) {
      // 越权用 HTTP 403（对齐 NestJS PlatformAdminGuard throw ApiException(..., 403)）
      throw new ApiException("仅平台超级管理员可操作", 403);
    }
  }

  // 逗号串 → id 列表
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
