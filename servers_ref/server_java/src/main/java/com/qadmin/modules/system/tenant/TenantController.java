package com.qadmin.modules.system.tenant;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.IpUtil;
import com.qadmin.common.LoginUser;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.Public;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.tenant.dto.TenantDto;
import com.qadmin.modules.system.tenant.entity.Tenant;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.servlet.http.HttpServletRequest;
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

// 租户管理控制器（对齐 NestJS tenant.controller.ts）
// 平台超管限定：除公开端点外，均要求当前登录用户属于系统租户(tenantId=0)，防租户管理员越权操作平台级资源
// 路由顺序：固定路径（simple-list/get-id-by-*/list）须声明在 /{id} 通配前
@RestController
@RequestMapping("system/tenant")
public class TenantController {

  private final TenantService tenantService;
  private final RedisService redis;

  public TenantController(TenantService tenantService, RedisService redis) {
    this.tenantService = tenantService;
    this.redis = redis;
  }

  // 启用租户列表，登录前下拉用，公开
  @Public
  @GetMapping("/simple-list")
  public DataObj<List<Tenant>> simpleList() {
    return DataObj.create(tenantService.getSimpleList());
  }

  // 按域名取启用租户编号，登录页自动定位，公开
  @Public
  @GetMapping("/get-id-by-website")
  public DataObj<Integer> getIdByWebsite(@RequestParam(value = "website", required = false) String website) {
    return DataObj.create(tenantService.getTenantIdByWebsite(website));
  }

  // 按租户名取启用租户编号，公开
  @Public
  @GetMapping("/get-id-by-name")
  public DataObj<Integer> getIdByName(@RequestParam(value = "name", required = false) String name) {
    return DataObj.create(tenantService.getTenantIdByName(name));
  }

  // 租户自助注册，公开（图形验证码 + 按 IP 限流防滥用，对齐 NestJS @Throttle 5/60s）
  @Public
  @PostMapping("/register")
  public Object register(@RequestBody TenantDto.ReqRegisterTenant dto, HttpServletRequest request) {
    String ip = IpUtil.getReqIp(request);
    String key = SysRedisKeys.tenantRegisterThrottle(ip);
    Long count = redis.incr(key);
    if (count != null && count == 1L) redis.expire(key, java.time.Duration.ofSeconds(60));
    if (count != null && count > 5) throw new ApiException("操作过于频繁，请稍后再试");
    tenantService.registerTenant(dto);
    return com.qadmin.common.Ok.success();
  }

  // 分页查询租户
  @GetMapping("/list")
  @RequiresPermissions("system:tenant:query")
  public PageTable list(@ModelAttribute TenantDto.ReqTenantList query) {
    requirePlatformAdmin();
    return tenantService.list(query);
  }

  // 租户详情（编辑回显）。须声明在 /list 等固定路径之后
  @GetMapping("/{id}")
  @RequiresPermissions("system:tenant:query")
  public DataObj<Tenant> one(@PathVariable Integer id) {
    requirePlatformAdmin();
    return DataObj.create(tenantService.findById(id));
  }

  // 新增租户
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:tenant:add")
  public Object add(@RequestBody TenantDto.ReqAddTenant dto) {
    requirePlatformAdmin();
    tenantService.createTenant(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑租户
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:tenant:edit")
  public Object update(@RequestBody TenantDto.ReqUpdateTenant dto) {
    requirePlatformAdmin();
    tenantService.updateTenant(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除租户（批量，逗号串）
  @DeleteMapping("/{ids}")
  @RequiresPermissions("system:tenant:remove")
  public Object delete(@PathVariable String ids) {
    requirePlatformAdmin();
    tenantService.deleteTenant(splitIds(ids), AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 平台超管校验（对齐 PlatformAdminGuard）：仅系统租户(tenantId=0)可操作租户/套餐管理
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
