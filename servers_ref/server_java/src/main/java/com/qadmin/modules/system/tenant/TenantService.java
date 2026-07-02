package com.qadmin.modules.system.tenant;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.common.TenantContext;
import com.qadmin.modules.system.config.ConfigService;
import com.qadmin.modules.system.auth.AuthService;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.modules.system.role.mapper.RoleMapper;
import com.qadmin.modules.system.tenant.dto.TenantDto;
import com.qadmin.modules.system.tenant.entity.Tenant;
import com.qadmin.modules.system.tenant.entity.TenantPackage;
import com.qadmin.modules.system.tenant.mapper.TenantMapper;
import com.qadmin.modules.system.user.entity.User;
import com.qadmin.modules.system.user.mapper.UserMapper;
import com.qadmin.shared.CryptoUtil;
import org.springframework.stereotype.Service;

// 租户领域服务（对齐 NestJS tenant.service.ts）
// 关联全程序化写中间表（sys_role_menu/sys_user_role），不建外键不用 ORM 关系
@Service
public class TenantService {

  private final TenantMapper tenantMapper;
  private final UserMapper userMapper;
  private final RoleMapper roleMapper;
  private final TenantPackageService packageService;
  private final ConfigService configService;
  private final AuthService authService;

  public TenantService(TenantMapper tenantMapper, UserMapper userMapper, RoleMapper roleMapper,
                       TenantPackageService packageService, ConfigService configService, AuthService authService) {
    this.tenantMapper = tenantMapper;
    this.userMapper = userMapper;
    this.roleMapper = roleMapper;
    this.packageService = packageService;
    this.configService = configService;
    this.authService = authService;
  }

  // 校验租户合法（存在/未停用/未过期），供拦截器、登录复用（对齐 validTenant）
  // 系统租户(0)始终合法；拒绝走 TENANT_* 语义码（HTTP 403 + body 403，停用/过期文案带 {name}，对齐权威 NestJS error_code.ts）
  public void validTenant(Integer tenantId) {
    if (tenantId == null || tenantId == Tenant.PACKAGE_ID_SYSTEM) return;
    Tenant tenant = tenantMapper.selectById(tenantId);
    if (tenant == null) throw BizErrors.bizError("TENANT_NOT_EXIST");
    if ("1".equals(tenant.getStatus())) throw BizErrors.bizError("TENANT_DISABLED", java.util.Map.of("name", tenant.getName()));
    if (tenant.getExpireTime() != null && tenant.getExpireTime().isBefore(LocalDateTime.now(ZoneOffset.UTC))) {
      throw BizErrors.bizError("TENANT_EXPIRED", java.util.Map.of("name", tenant.getName()));
    }
  }

  // 启用租户列表（登录页下拉，公开，对齐 getSimpleList）
  public List<Tenant> getSimpleList() {
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.select("tenant_id", "name").eq("status", "0").orderByAsc("create_time");
    return tenantMapper.selectList(qw);
  }

  // 按绑定域名查启用租户编号（登录页按域名自动定位，公开，对齐 getTenantIdByWebsite）
  public Integer getTenantIdByWebsite(String website) {
    if (website == null || website.isEmpty()) return null;
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.select("tenant_id").eq("website", website).eq("status", "0").orderByAsc("tenant_id").last("LIMIT 1");
    Tenant tenant = tenantMapper.selectOne(qw);
    return tenant == null ? null : tenant.getTenantId();
  }

  // 按租户名查启用租户编号（登录页按名取号，公开，对齐 getTenantIdByName）
  public Integer getTenantIdByName(String name) {
    if (name == null || name.isEmpty()) return null;
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.select("tenant_id").eq("name", name).eq("status", "0").last("LIMIT 1");
    Tenant tenant = tenantMapper.selectOne(qw);
    return tenant == null ? null : tenant.getTenantId();
  }

  // 全部启用租户编号（定时任务按租户遍历用，对齐 getTenantIdList）
  public List<Integer> getTenantIdList() {
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.select("tenant_id").eq("status", "0");
    List<Tenant> rows = tenantMapper.selectList(qw);
    List<Integer> ids = new ArrayList<>();
    for (Tenant t : rows) ids.add(t.getTenantId());
    return ids;
  }

  // 某租户套餐可用菜单编号（对齐 getTenantAllowedMenuIds）
  // 系统租户(0)返回 null 表示不受套餐限制；租户不存在返回空 → 越权裁剪后无可用菜单
  public List<Integer> getTenantAllowedMenuIds(Integer tenantId) {
    if (tenantId == null || tenantId == 0) return null;
    Tenant tenant = tenantMapper.selectById(tenantId);
    if (tenant == null) return new ArrayList<>();
    TenantPackage pkg = packageService.findById(tenant.getPackageId());
    return pkg == null ? new ArrayList<>() : (pkg.getMenuIds() == null ? new ArrayList<>() : pkg.getMenuIds());
  }

  // 租户自助注册：受系统配置开关与默认套餐控制，复用 createTenant（公开，对齐 registerTenant）
  public void registerTenant(TenantDto.ReqRegisterTenant dto) {
    String enabled = configService.lazyFindByConfigKey("tenant_register_enabled");
    if (!"true".equals(enabled) && !"1".equals(enabled) && !"Y".equals(enabled)) {
      throw new ApiException("租户注册未开放");
    }
    // 防滥用：自助注册必须通过图形验证码（命中即删）
    authService.checkImgCaptcha(dto.getUuid(), dto.getCode());
    String packageIdStr = configService.lazyFindByConfigKey("tenant_register_package_id");
    Integer packageId = parseIntOrNull(packageIdStr);
    if (packageId == null || packageId <= 0) throw new ApiException("租户注册套餐未配置");
    TenantDto.ReqAddTenant addDto = new TenantDto.ReqAddTenant();
    addDto.setName(dto.getName());
    addDto.setContactName(dto.getContactName() == null ? "" : dto.getContactName());
    addDto.setContactMobile(dto.getContactMobile() == null ? "" : dto.getContactMobile());
    addDto.setWebsite(null);
    addDto.setStatus("0");
    addDto.setPackageId(packageId);
    addDto.setExpireTime(null);
    addDto.setAccountCount(0);
    addDto.setUsername(dto.getUsername());
    addDto.setPassword(dto.getPassword());
    createTenant(addDto, "register");
  }

  // 新增租户：建租户 → 在新租户上下文内建管理员角色+用户+中间表绑定 → 回填 contactUserId（对齐 createTenant）
  public Integer createTenant(TenantDto.ReqAddTenant dto, String createBy) {
    validNameDuplicate(dto.getName(), null);
    validWebsiteDuplicate(dto.getWebsite(), null);
    TenantPackage pkg = packageService.validPackage(dto.getPackageId());

    // 1. 建租户记录（sys_tenant 不隔离，正常 insert）
    Tenant tenant = new Tenant();
    tenant.setName(dto.getName());
    tenant.setContactName(dto.getContactName());
    tenant.setContactMobile(dto.getContactMobile());
    // 空域名存 NULL 而非空串：MySQL 唯一索引 uk_website 下多个 NULL 不冲突、多个 "" 会冲突（对齐 NestJS dto.website || null）
    tenant.setWebsite(emptyToNull(dto.getWebsite()));
    tenant.setStatus(dto.getStatus() == null ? "0" : dto.getStatus());
    tenant.setPackageId(dto.getPackageId());
    tenant.setExpireTime(dto.getExpireTime());
    tenant.setAccountCount(dto.getAccountCount() == null ? 0 : dto.getAccountCount());
    tenant.setCreateBy(createBy);
    tenant.setUpdateBy(createBy);
    try {
      tenantMapper.insert(tenant);
    } catch (org.springframework.dao.DuplicateKeyException e) {
      // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底转友好提示（对齐 NestJS 1062 捕获）
      throw new ApiException("该域名已被其他租户绑定，请更换");
    }
    Integer tenantId = tenant.getTenantId();

    // 2. 在新租户上下文内建管理员角色+用户（TenantLine 插件据上下文自动填 tenant_id）
    // 平台超管登录态此处 ignore=true、tenantId=0；临时切到新租户上下文，操作后恢复
    Integer prevTid = TenantContext.get();
    boolean prevIgnore = TenantContext.isIgnore();
    try {
      TenantContext.setIgnore(false);
      TenantContext.set(tenantId);

      // 2.1 管理员角色：用 tenant_admin 而非 admin（admin 在登录态被授予 *:*:* 全局旁路）
      // 租户管理员权限须由套餐菜单计算，限定在本租户可用范围内
      Role role = new Role();
      role.setRoleName("租户管理员");
      role.setRoleKey("tenant_admin");
      role.setRoleSort(0);
      role.setDataScope("1");
      role.setMenuCheckStrictly(true);
      role.setDeptCheckStrictly(true);
      role.setStatus("0");
      role.setRemark("系统自动生成");
      role.setCreateBy(createBy);
      role.setUpdateBy(createBy);
      roleMapper.insert(role);
      Integer roleId = role.getRoleId();
      // 角色-菜单中间表（套餐菜单全集）
      List<Integer> menuIds = pkg.getMenuIds();
      if (menuIds != null && !menuIds.isEmpty()) roleMapper.insertRoleMenus(roleId, menuIds);

      // 2.2 管理员用户
      User user = new User();
      user.setUserName(dto.getUsername());
      user.setNickName(dto.getUsername());
      user.setPassword(CryptoUtil.hashPassword(dto.getPassword()));
      user.setSalt("");
      user.setStatus("0");
      user.setCreateBy(createBy);
      user.setUpdateBy(createBy);
      userMapper.insert(user);
      Integer userId = user.getUserId();
      // 用户-角色中间表
      userMapper.insertUserRoles(userId, new ArrayList<>(List.of(roleId)));

      // 3. 回填租户管理员用户编号
      Tenant upd = new Tenant();
      upd.setTenantId(tenantId);
      upd.setContactUserId(userId);
      upd.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      tenantMapper.updateById(upd);
    } finally {
      // 恢复平台超管上下文
      TenantContext.set(prevTid);
      TenantContext.setIgnore(prevIgnore);
    }
    return tenantId;
  }

  // 编辑租户；套餐变化时级联更新该租户角色权限（对齐 updateTenant）
  public void updateTenant(TenantDto.ReqUpdateTenant dto, String updateBy) {
    Tenant old = tenantMapper.selectById(dto.getTenantId());
    if (old == null) throw new ApiException("租户不存在");
    if (old.getPackageId() != null && old.getPackageId() == Tenant.PACKAGE_ID_SYSTEM) throw new ApiException("系统租户不允许修改");
    validNameDuplicate(dto.getName(), dto.getTenantId());
    validWebsiteDuplicate(dto.getWebsite(), dto.getTenantId());
    TenantPackage pkg = packageService.validPackage(dto.getPackageId());
    Tenant upd = new Tenant();
    upd.setTenantId(dto.getTenantId());
    upd.setName(dto.getName());
    upd.setContactName(dto.getContactName());
    upd.setContactMobile(dto.getContactMobile());
    // 空域名存 NULL（对齐 NestJS dto.website || null + uk_website 唯一索引语义）
    upd.setWebsite(emptyToNull(dto.getWebsite()));
    upd.setStatus(dto.getStatus());
    upd.setPackageId(dto.getPackageId());
    upd.setExpireTime(dto.getExpireTime());
    upd.setAccountCount(dto.getAccountCount());
    upd.setUpdateBy(updateBy);
    upd.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    try {
      tenantMapper.updateById(upd);
    } catch (org.springframework.dao.DuplicateKeyException e) {
      // 并发下唯一索引兜底转友好提示（对齐 NestJS 1062 捕获）
      throw new ApiException("该域名已被其他租户绑定，请更换");
    }
    if (old.getPackageId() != null && !old.getPackageId().equals(dto.getPackageId())) {
      updateTenantRoleMenu(dto.getTenantId(), pkg.getMenuIds());
    }
  }

  // 删除租户（系统租户禁删，软删，对齐 deleteTenant）
  public void deleteTenant(List<Integer> tenantIdArr, String updateBy) {
    if (tenantIdArr == null || tenantIdArr.isEmpty()) return;
    for (Integer tenantId : tenantIdArr) {
      Tenant tenant = tenantMapper.selectById(tenantId);
      if (tenant != null && tenant.getPackageId() != null && tenant.getPackageId() == Tenant.PACKAGE_ID_SYSTEM) {
        throw new ApiException("系统租户不允许删除");
      }
    }
    // 软删（del_flag='2'）+ 审计：一条 UPDATE ... WHERE tenant_id IN(...)，不逐条循环
    com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper<Tenant> uw = new com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper<>();
    uw.set("del_flag", "2").set("update_by", updateBy).set("update_time", LocalDateTime.now(ZoneOffset.UTC)).in("tenant_id", tenantIdArr);
    tenantMapper.update(null, uw);
  }

  // 套餐菜单变更时级联更新某租户角色权限（对齐 updateTenantRoleMenu）
  // 管理员角色(tenant_admin)替换为套餐菜单全集，其他角色取交集（剔除越权菜单）
  public void updateTenantRoleMenu(Integer tenantId, List<Integer> menuIds) {
    List<Integer> allowed = menuIds == null ? new ArrayList<>() : menuIds;
    Integer prevTid = TenantContext.get();
    boolean prevIgnore = TenantContext.isIgnore();
    try {
      TenantContext.setIgnore(false);
      TenantContext.set(tenantId);
      QueryWrapper<Role> qw = new QueryWrapper<>();
      List<Role> roles = roleMapper.selectList(qw);
      for (Role role : roles) {
        List<Integer> newMenuIds;
        if ("tenant_admin".equals(role.getRoleKey())) {
          newMenuIds = new ArrayList<>(allowed);
        } else {
          List<Integer> current = roleMapper.selectMenuIdsByRoleId(role.getRoleId());
          newMenuIds = new ArrayList<>();
          for (Integer mid : current) if (allowed.contains(mid)) newMenuIds.add(mid);
        }
        roleMapper.deleteRoleMenus(role.getRoleId());
        if (!newMenuIds.isEmpty()) roleMapper.insertRoleMenus(role.getRoleId(), newMenuIds);
      }
    } finally {
      TenantContext.set(prevTid);
      TenantContext.setIgnore(prevIgnore);
    }
  }

  // 套餐菜单变更入口，供 package controller 级联调用：更新所有用该套餐的租户（对齐 onPackageMenuChange）
  public void onPackageMenuChange(Integer packageId, List<Integer> menuIds) {
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.eq("package_id", packageId);
    List<Tenant> tenants = tenantMapper.selectList(qw);
    for (Tenant tenant : tenants) updateTenantRoleMenu(tenant.getTenantId(), menuIds);
  }

  // 统计仍在使用某套餐的租户数（删除套餐前校验，对齐 countByPackageId）
  public long countByPackageId(Integer packageId) {
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.eq("package_id", packageId);
    return tenantMapper.selectCount(qw);
  }

  // 分页查询租户（对齐 list）
  public PageTable list(TenantDto.ReqTenantList query) {
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    if (query.getName() != null && !query.getName().isEmpty()) qw.like("name", query.getName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<Tenant> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Tenant> result = tenantMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过 id 查询（对齐 findById）
  public Tenant findById(Integer tenantId) {
    return tenantMapper.selectById(tenantId);
  }

  // 租户名唯一校验（排除自身）
  private void validNameDuplicate(String name, Integer excludeId) {
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.eq("name", name).last("LIMIT 1");
    Tenant exist = tenantMapper.selectOne(qw);
    if (exist != null && !exist.getTenantId().equals(excludeId)) throw new ApiException("租户名已存在，请更换");
  }

  // 绑定域名唯一校验（空域名不参与，允许多租户不绑定），防域名定位路由到任意租户
  private void validWebsiteDuplicate(String website, Integer excludeId) {
    if (website == null || website.isEmpty()) return;
    QueryWrapper<Tenant> qw = new QueryWrapper<>();
    qw.eq("website", website).last("LIMIT 1");
    Tenant exist = tenantMapper.selectOne(qw);
    if (exist != null && !exist.getTenantId().equals(excludeId)) throw new ApiException("该域名已被其他租户绑定，请更换");
  }

  // 空/空白字符串转 NULL（域名落库用，配合 uk_website 唯一索引：NULL 不互斥、空串会互斥）
  private String emptyToNull(String s) {
    return s == null || s.isEmpty() ? null : s;
  }

  // 字符串转 int，非法返回 null
  private Integer parseIntOrNull(String s) {
    if (s == null || s.isEmpty()) return null;
    try {
      return Integer.valueOf(s.trim());
    } catch (NumberFormatException e) {
      return null;
    }
  }
}
