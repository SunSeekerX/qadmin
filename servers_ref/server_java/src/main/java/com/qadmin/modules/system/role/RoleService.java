package com.qadmin.modules.system.role;

import java.time.LocalDateTime;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.common.TenantContext;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.dept.DeptService;
import com.qadmin.modules.system.dept.entity.Dept;
import com.qadmin.modules.system.role.dto.RoleDto;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.modules.system.role.mapper.RoleMapper;
import com.qadmin.modules.system.tenant.TenantService;
import com.qadmin.modules.system.user.UserService;
import com.qadmin.modules.system.user.dto.UserDto;
import com.qadmin.modules.system.user.entity.User;
import com.qadmin.modules.system.user.mapper.UserMapper;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

// 角色领域服务（对齐 NestJS role.service.ts）。角色-菜单/部门/用户关联全程序化查中间表
@Service
public class RoleService {

  private final RoleMapper roleMapper;
  private final UserMapper userMapper;
  private final UserService userService;
  private final DeptService deptService;
  private final TenantService tenantService;
  private final AppProperties props;
  private final RedisService redis;
  // 用于校验所选菜单真实存在（对齐 NestJS menuService.listByIdArr 过滤）
  private final com.qadmin.modules.system.menu.mapper.MenuMapper menuMapper;

  public RoleService(RoleMapper roleMapper, UserMapper userMapper, UserService userService,
                     DeptService deptService, TenantService tenantService, AppProperties props, RedisService redis,
                     com.qadmin.modules.system.menu.mapper.MenuMapper menuMapper) {
    this.roleMapper = roleMapper;
    this.userMapper = userMapper;
    this.userService = userService;
    this.deptService = deptService;
    this.tenantService = tenantService;
    this.props = props;
    this.redis = redis;
    this.menuMapper = menuMapper;
  }

  // 超级管理员角色(role_key='admin' 或 role_id=1)是权限锚点(getInfo 特判为 *:*:*)，禁止修改/删除/改成员（对齐 NestJS assertNotSuperAdminRole）
  private void assertNotSuperAdminRole(Role role) {
    if (role != null && ("admin".equals(role.getRoleKey()) || (role.getRoleId() != null && role.getRoleId() == 1))) {
      throw new ApiException("超级管理员角色受保护，不允许修改或删除");
    }
  }

  // 超管角色成员不允许经授权接口(selectAll/cancel)增删，防绕过角色锚点保护（对齐 NestJS assertNotSuperAdminRoleId）
  private void assertNotSuperAdminRoleId(Integer roleId) {
    if (roleId == null) return;
    boolean prevIgnore = TenantContext.isIgnore();
    TenantContext.setIgnore(true);
    Role role;
    try {
      role = roleMapper.selectById(roleId);
    } finally {
      TenantContext.setIgnore(prevIgnore);
    }
    if (role != null) assertNotSuperAdminRole(role);
  }

  // 通过 id 查（受租户过滤）
  public Role findById(Integer roleId) {
    return roleMapper.selectById(roleId);
  }

  // 分页查询角色列表（对齐 list）
  public PageTable list(RoleDto.ReqRoleList query) {
    QueryWrapper<Role> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0");
    if (query.getRoleName() != null && !query.getRoleName().isEmpty()) qw.like("role_name", query.getRoleName());
    if (query.getRoleKey() != null && !query.getRoleKey().isEmpty()) qw.like("role_key", query.getRoleKey());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "create_time", query.getBeginTime(), query.getEndTime());
    qw.orderByAsc("role_sort").orderByAsc("create_time");
    Page<Role> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Role> result = roleMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 新增或编辑角色（对齐 addOrUpdate），维护 sys_role_menu 中间表，事务原子
  @Transactional
  public void addOrUpdate(RoleDto.ReqSaveRole dto, String userName) {
    // 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权
    assertMenusInTenantPackage(dto.getMenuIds());
    Role role = new Role();
    role.setRoleName(dto.getRoleName());
    role.setRoleKey(dto.getRoleKey());
    role.setRoleSort(dto.getRoleSort());
    role.setStatus(dto.getStatus());
    role.setDataScope(dto.getDataScope());
    role.setMenuCheckStrictly(dto.getMenuCheckStrictly());
    role.setDeptCheckStrictly(dto.getDeptCheckStrictly());
    role.setRemark(dto.getRemark());

    if (dto.getRoleId() != null) {
      Role exist = roleMapper.selectById(dto.getRoleId());
      if (exist == null) throw new ApiException("角色不存在或不属于当前租户");
      assertNotSuperAdminRole(exist);
      // 更新：校验 roleKey 在当前租户内唯一（仅比对未删除行 + 排除自身，防把本角色改成与他角色相同的权限字符），对齐 NestJS
      QueryWrapper<Role> dupQw = new QueryWrapper<>();
      dupQw.eq("role_key", dto.getRoleKey()).eq("del_flag", "0").ne("role_id", dto.getRoleId());
      if (roleMapper.selectCount(dupQw) > 0) throw new ApiException("角色权限字符已存在，请更换");
      role.setRoleId(dto.getRoleId());
      role.setTenantId(exist.getTenantId());
      role.setUpdateBy(userName);
      role.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
      roleMapper.updateById(role);
      roleMapper.deleteRoleMenus(dto.getRoleId());
    } else {
      // 新增：校验 roleKey 在当前租户内唯一（仅比对未删除行，防重复权限字符导致权限判定歧义），对齐 NestJS
      QueryWrapper<Role> dupQw = new QueryWrapper<>();
      dupQw.eq("role_key", dto.getRoleKey()).eq("del_flag", "0");
      if (roleMapper.selectCount(dupQw) > 0) throw new ApiException("角色权限字符已存在，请更换");
      Integer tenantId = TenantContext.get();
      role.setTenantId(tenantId == null ? 0 : tenantId);
      role.setCreateBy(userName);
      role.setUpdateBy(userName);
      roleMapper.insert(role);
    }
    Integer roleId = role.getRoleId();
    if (dto.getMenuIds() != null && !dto.getMenuIds().isEmpty()) {
      // 仅写入真实存在的菜单 id，过滤掉不存在项（对齐 NestJS menuService.listByIdArr 解析）
      List<com.qadmin.modules.system.menu.entity.Menu> existsMenus = menuMapper.selectByIds(dto.getMenuIds());
      List<Integer> validMenuIds = new ArrayList<>();
      for (com.qadmin.modules.system.menu.entity.Menu m : existsMenus) validMenuIds.add(m.getMenuId());
      if (!validMenuIds.isEmpty()) roleMapper.insertRoleMenus(roleId, validMenuIds);
    }
    // 编辑角色(菜单/名称等变更)后失效该角色下用户的登录态，使新权限立即生效；新增角色无关联用户
    if (dto.getRoleId() != null) {
      SysRedisKeys.clearUserSessionCacheBatch(redis, userMapper.selectUserIdsByRoleIds(List.of(roleId)));
    }
  }

  // 删除角色（软删，对齐 delete），批量单条 UPDATE
  @Transactional
  public void delete(List<Integer> roleIds, String userName) {
    if (roleIds == null || roleIds.isEmpty()) return;
    // 先按当前租户作用域过滤出真正拥有的角色（selectByIds 走 TenantLineInnerInterceptor，外租户 id 直接被滤掉）
    // 后续超管校验、取受影响用户、软删一律只用这个 owned 集合，防跨租户软删 + 跨租户强退
    List<Role> ownedRoles = roleMapper.selectByIds(roleIds);
    if (ownedRoles.isEmpty()) return;
    List<Integer> ownedIds = new ArrayList<>();
    for (Role role : ownedRoles) { assertNotSuperAdminRole(role); ownedIds.add(role.getRoleId()); }
    // 删除前先取受影响用户（仅本租户角色），删后失效其登录态
    List<Integer> affectedUserIds = userMapper.selectUserIdsByRoleIds(ownedIds);
    // 批量软删：单条 UPDATE ... SET del_flag='2' WHERE role_id IN (...)。
    // 走 BaseMapper.update(UpdateWrapper)，由 TenantLineInnerInterceptor 自动追加 tenant_id 条件（对齐 NestJS applyTenantToUpdate）
    UpdateWrapper<Role> uw = new UpdateWrapper<>();
    uw.set("del_flag", "2").set("update_by", userName).set("update_time", LocalDateTime.now(java.time.ZoneOffset.UTC))
        .in("role_id", ownedIds);
    roleMapper.update(null, uw);
    SysRedisKeys.clearUserSessionCacheBatch(redis, affectedUserIds);
  }

  // 分配数据权限（对齐 updateDataScope），维护 sys_role_dept 中间表，事务原子
  @Transactional
  public void updateDataScope(RoleDto.ReqDataScope dto, String userName) {
    Role exist = roleMapper.selectById(dto.getRoleId());
    if (exist == null) throw new ApiException("角色不存在或不属于当前租户");
    assertNotSuperAdminRole(exist);
    // 先校验传入的所有部门都属于当前租户（listByIdArr 已按租户过滤），含外租户部门则拒绝
    List<Integer> deptIds = dto.getDeptIds() == null ? new ArrayList<>() : dto.getDeptIds();
    if (!deptIds.isEmpty()) {
      List<Dept> owned = deptService.listByIdArr(deptIds);
      if (owned.size() != deptIds.size()) throw new ApiException("存在不属于当前租户的部门，操作被拒绝");
    }
    // 父子联动(deptCheckStrictly)时只存叶子部门，排除所有父级（对齐 listByIdArrFilter）
    List<Integer> toStore;
    if (Boolean.TRUE.equals(dto.getDeptCheckStrictly())) {
      toStore = new ArrayList<>();
      for (Dept leaf : deptService.listByIdArrFilter(deptIds)) toStore.add(leaf.getDeptId());
    } else {
      toStore = deptIds;
    }
    Role role = new Role();
    role.setRoleId(dto.getRoleId());
    role.setDataScope(dto.getDataScope());
    role.setDeptCheckStrictly(dto.getDeptCheckStrictly());
    role.setUpdateBy(userName);
    role.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    roleMapper.updateById(role);
    roleMapper.deleteRoleDepts(dto.getRoleId());
    if (!toStore.isEmpty()) {
      roleMapper.insertRoleDepts(dto.getRoleId(), toStore);
    }
    // 数据权限变更后失效该角色下用户的登录态
    SysRedisKeys.clearUserSessionCacheBatch(redis, userMapper.selectUserIdsByRoleIds(List.of(dto.getRoleId())));
  }

  // 改角色状态（对齐 changeStatus）
  public void changeStatus(Integer roleId, String status, String userName) {
    Role exist = roleMapper.selectById(roleId);
    if (exist == null) throw new ApiException("角色不存在或不属于当前租户");
    assertNotSuperAdminRole(exist);
    Role r = new Role();
    r.setRoleId(roleId);
    r.setStatus(status);
    r.setUpdateBy(userName);
    r.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    roleMapper.updateById(r);
    // 角色状态变更后失效该角色下用户的登录态
    SysRedisKeys.clearUserSessionCacheBatch(redis, userMapper.selectUserIdsByRoleIds(List.of(roleId)));
  }

  // 角色下用户分页 / 未分配用户分页（对齐 allocatedListByRoleId）
  // 复用 userService.list 口径：createBy 自连接 + roleId 已/未分配 + userName/phonenumber 筛选
  public PageTable allocatedList(RoleDto.ReqAllocatedList query, boolean reverse) {
    UserDto.ReqUserList userQuery = new UserDto.ReqUserList();
    userQuery.setPageNum(query.getPageNum());
    userQuery.setPageSize(query.getPageSize());
    userQuery.setUserName(query.getUserName());
    userQuery.setPhonenumber(query.getPhonenumber());
    return userService.list(userQuery, query.getRoleId(), reverse, null);
  }

  // 取消角色下用户（对齐 cancel）
  public void cancel(Integer roleId, List<Integer> userIds) {
    if (userIds == null || userIds.isEmpty()) return;
    assertRoleAndUsersSameTenant(roleId, userIds);
    assertNotSuperAdminRoleId(roleId);
    userMapper.deleteRoleUsers(roleId, userIds);
    // 角色成员变更后失效相关用户登录态
    SysRedisKeys.clearUserSessionCacheBatch(redis, userIds);
  }

  // 给角色添加用户（对齐 selectAll）
  public void selectAll(Integer roleId, List<Integer> userIds) {
    if (userIds == null || userIds.isEmpty()) return;
    assertRoleAndUsersSameTenant(roleId, userIds);
    assertNotSuperAdminRoleId(roleId);
    roleMapper.insertRoleUsers(roleId, userIds);
    // 角色成员变更后失效相关用户登录态
    SysRedisKeys.clearUserSessionCacheBatch(redis, userIds);
  }

  // 同租户校验：角色与待绑定用户必须都属于当前租户（裸中间表写入无 SELECT 可依赖，显式校验，对齐 assertRoleAndUsersSameTenant）
  private void assertRoleAndUsersSameTenant(Integer roleId, List<Integer> userIds) {
    if (TenantContext.isIgnore()) return;
    Integer tenantId = TenantContext.get();
    if (tenantId == null) return;
    // 跨租户探测角色归属：忽略过滤读出后显式比对，保留友好报错
    boolean prevIgnore = TenantContext.isIgnore();
    Role role;
    try {
      TenantContext.setIgnore(true);
      role = roleMapper.selectById(roleId);
    } finally {
      TenantContext.setIgnore(prevIgnore);
    }
    if (role == null || role.getTenantId() == null || !role.getTenantId().equals(tenantId)) {
      throw new ApiException("角色不存在或不属于当前租户");
    }
    if (userIds.isEmpty()) return;
    Long count = userMapper.selectCount(new com.baomidou.mybatisplus.core.conditions.query.QueryWrapper<User>()
        .in("user_id", userIds).eq("tenant_id", tenantId));
    if (count == null || count != userIds.size()) {
      throw new ApiException("存在不属于当前租户的用户，操作被拒绝");
    }
  }

  // 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权（对齐 assertMenusInTenantPackage）
  private void assertMenusInTenantPackage(List<Integer> menuIds) {
    if (TenantContext.isIgnore() || !props.isTenantEnable()) return;
    Integer tenantId = TenantContext.get();
    if (tenantId == null || tenantId == 0) return;
    List<Integer> allowed = tenantService.getTenantAllowedMenuIds(tenantId);
    if (allowed == null) return;
    Set<Integer> allowedSet = new HashSet<>(allowed);
    if (menuIds != null) {
      for (Integer id : menuIds) {
        if (!allowedSet.contains(id)) throw new ApiException("所选菜单超出当前租户套餐范围");
      }
    }
  }
}
