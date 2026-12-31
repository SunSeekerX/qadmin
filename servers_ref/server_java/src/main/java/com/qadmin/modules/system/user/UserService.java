package com.qadmin.modules.system.user;

import java.time.LocalDateTime;
import java.util.ArrayList;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.common.TenantContext;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.dept.entity.Dept;
import com.qadmin.modules.system.dept.mapper.DeptMapper;
import com.qadmin.modules.system.post.PostService;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.modules.system.role.mapper.RoleMapper;
import com.qadmin.modules.system.tenant.entity.Tenant;
import com.qadmin.modules.system.tenant.mapper.TenantMapper;
import com.qadmin.modules.system.user.dto.UserDto;
import com.qadmin.modules.system.user.entity.User;
import com.qadmin.modules.system.user.mapper.UserMapper;
import com.qadmin.shared.CryptoUtil;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

// 用户领域服务（对齐 NestJS user.service.ts）。关联 dept/roles/posts 全程序化查中间表
@Service
public class UserService {

  // 超级管理员账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除/编辑（对齐 NestJS SUPER_ADMIN_USER_ID）
  private static final int SUPER_ADMIN_USER_ID = 1;

  private final UserMapper userMapper;
  private final RoleMapper roleMapper;
  private final DeptMapper deptMapper;
  private final TenantMapper tenantMapper;
  private final PostService postService;
  private final RedisService redis;
  private final AppProperties props;

  public UserService(UserMapper userMapper, RoleMapper roleMapper, DeptMapper deptMapper,
                     TenantMapper tenantMapper, PostService postService, RedisService redis, AppProperties props) {
    this.userMapper = userMapper;
    this.roleMapper = roleMapper;
    this.deptMapper = deptMapper;
    this.tenantMapper = tenantMapper;
    this.postService = postService;
    this.redis = redis;
    this.props = props;
  }

  // 通过 id 查（受租户过滤；判多会话/demo 用）
  public User findById(Integer userId) {
    return userMapper.selectById(userId);
  }

  // 通过 id 查用户全量信息：含 dept + roles，受当前租户过滤（对齐 NestJS userAllInfo）
  public User userAllInfo(Integer userId) {
    return userAllInfo(userId, null);
  }

  public User userAllInfo(Integer userId, String dataScopeSql) {
    QueryWrapper<User> query = new QueryWrapper<User>().eq("user_id", userId).eq("del_flag", "0");
    if (dataScopeSql != null && !dataScopeSql.isEmpty()) query.apply(dataScopeSql);
    User user = userMapper.selectOne(query);
    if (user == null) return null;
    attachDeptAndRoles(user);
    return user;
  }

  // 通过 id 查用户全量信息：含 dept + roles，忽略租户过滤（getInfo/getRouters 用）
  // 对齐 findOneUserAllById：排除停用和删除（del_flag=0 status=0）
  public User findOneUserAllById(Integer userId) {
    boolean prevIgnore = TenantContext.isIgnore();
    TenantContext.setIgnore(true);
    try {
      QueryWrapper<User> qw = new QueryWrapper<>();
      qw.eq("user_id", userId).eq("status", "0");
      // @TableLogic 自动加 del_flag=0
      User user = userMapper.selectOne(qw);
      if (user == null) return null;
      attachDeptAndRoles(user);
      return user;
    } finally {
      TenantContext.setIgnore(prevIgnore);
    }
  }

  // 装填部门（status=0 del_flag=0）和角色（status=0 del_flag=0）
  private void attachDeptAndRoles(User user) {
    if (user.getDeptId() != null) {
      Dept dept = deptMapper.selectById(user.getDeptId());
      if (dept != null && "0".equals(dept.getStatus()) && "0".equals(dept.getDelFlag())) user.setDept(dept);
    }
    List<Integer> roleIds = userMapper.selectRoleIdsByUserId(user.getUserId());
    if (roleIds != null && !roleIds.isEmpty()) {
      QueryWrapper<Role> qw = new QueryWrapper<>();
      qw.in("role_id", roleIds).eq("status", "0");
      user.setRoles(roleMapper.selectList(qw));
    } else {
      user.setRoles(new ArrayList<>());
    }
  }

  // 鉴权行：取用户真实租户 + 状态 + del_flag（绕过软删过滤，读已删用户）。对齐 findAuthRow
  // 返回 {userId, tenantId, status, delFlag}，调用方据此判停用/删除/租户一致
  public java.util.Map<String, Object> findAuthRow(Integer userId) {
    return userMapper.selectAuthRow(userId);
  }

  // 通过用户名取用户（含 password/salt），排除停用和删除（登录用）。对齐 findOneByUsername
  public User findByUserName(String username) {
    QueryWrapper<User> qw = new QueryWrapper<>();
    qw.eq("user_name", username).eq("status", "0");
    User user = userMapper.selectOne(qw);
    if (user != null && user.getDeptId() != null) {
      user.setDept(deptMapper.selectById(user.getDeptId()));
    }
    return user;
  }

  // 通过用户名取用户（排除删除，不限状态）。对齐 findOneByUserNameState（新增/编辑查重用）
  public User findByUserNameState(String username) {
    QueryWrapper<User> qw = new QueryWrapper<>();
    qw.eq("user_name", username);
    return userMapper.selectOne(qw);
  }

  // 通过用户名取用户（排除删除 + 停用）。对齐 findOneByUsername（导入查重用，停用同名账号也算占用）
  public User findOneByUsername(String username) {
    QueryWrapper<User> qw = new QueryWrapper<>();
    qw.eq("user_name", username).eq("status", "0");
    return userMapper.selectOne(qw);
  }

  // ========== 用户 CRUD ==========

  // 分页查询用户列表（对齐 list）
  public PageTable list(UserDto.ReqUserList query) {
    return list(query, null, null, null);
  }

  // 分页查询用户列表（对齐 list）：支持角色筛选 + 数据权限 SQL 注入
  // 数据范围针对被读取用户本身，传 null 不限。
  public PageTable list(UserDto.ReqUserList query, Integer roleId, Boolean reverse, String dataScopeSql) {
    QueryWrapper<User> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0");
    if (query.getUserName() != null && !query.getUserName().isEmpty()) qw.like("user_name", query.getUserName());
    if (query.getPhonenumber() != null && !query.getPhonenumber().isEmpty()) qw.like("phonenumber", query.getPhonenumber());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "create_time", query.getBeginTime(), query.getEndTime());
    if (query.getDeptId() != null) {
      // 按部门子树过滤：mpath 包含该部门 id（对齐 innerJoinAndSelect dept concat('.',mpath) like）
      qw.inSql("dept_dept_id",
          "SELECT dept_id FROM sys_dept WHERE del_flag = '0' AND CONCAT('.', mpath) LIKE '%." + query.getDeptId() + ".%'");
    }
    if (dataScopeSql != null && !dataScopeSql.isEmpty()) qw.apply(dataScopeSql);
    // 角色筛选：已分配该角色 / 未分配该角色（对齐 allocatedListByRoleId）
    if (roleId != null) {
      String inSet = "SELECT user_id FROM sys_user_role ur INNER JOIN sys_role r ON r.role_id = ur.role_id"
          + " WHERE r.del_flag = '0' AND ur.role_id = " + roleId;
      if (Boolean.TRUE.equals(reverse)) qw.notInSql("user_id", inSet);
      else qw.inSql("user_id", inSet);
    }
    qw.orderByAsc("create_time");
    Page<User> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<User> result = userMapper.selectPage(page, qw);
    // 装填部门名（前端列表展示）
    for (User u : result.getRecords()) {
      if (u.getDeptId() != null) u.setDept(deptMapper.selectById(u.getDeptId()));
    }
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 新增用户（对齐 addUser）
  @Transactional
  public void addUser(UserDto.ReqAddUser dto, String userName) {
    // 角色/部门归属校验（含外租户即拒绝）+ 禁止分配超管角色 + 账号配额校验
    assertNoSuperAdminRole(dto.getRoleIds());
    resolveRoles(dto.getRoleIds());
    resolveDept(dto.getDeptId());
    Integer tenantId = TenantContext.get();
    validAccountCount(tenantId == null ? 0 : tenantId, 1);
    User user = new User();
    user.setUserName(dto.getUserName());
    user.setNickName(dto.getNickName());
    user.setUserType(dto.getUserType() == null ? "00" : dto.getUserType());
    user.setEmail(dto.getEmail());
    user.setPhonenumber(dto.getPhonenumber());
    user.setSex(dto.getSex() == null ? "0" : dto.getSex());
    user.setAvatar(dto.getAvatar() == null ? "" : dto.getAvatar());
    user.setStatus(dto.getStatus() == null ? "0" : dto.getStatus());
    user.setRemark(dto.getRemark());
    user.setDeptId(dto.getDeptId());
    user.setAllowMultiSession(0);
    user.setLoginIp("");
    if (dto.getPassword() != null && !dto.getPassword().isEmpty()) {
      user.setSalt("");
      user.setPassword(CryptoUtil.hashPassword(dto.getPassword()));
    } else {
      user.setSalt("");
      user.setPassword("");
    }
    user.setTenantId(tenantId == null ? 0 : tenantId);
    user.setCreateBy(userName);
    user.setUpdateBy(userName);
    userMapper.insert(user);
    // 程序化写角色/岗位中间表
    bindRoles(user.getUserId(), dto.getRoleIds());
    bindPosts(user.getUserId(), dto.getPostIds());
  }

  // 编辑用户（对齐 updateUser）
  @Transactional
  public void updateUser(UserDto.ReqUpdateUser dto, String userName) {
    // 超管账号(user_id=1)不经用户管理编辑(防剥离其 admin 角色锚点；本人资料走 profile 接口)
    assertNotSuperAdminUser(dto.getUserId());
    User exist = userMapper.selectById(dto.getUserId());
    if (exist == null) throw new ApiException("用户不存在或不属于当前租户");
    // 角色/部门归属校验（含外租户即拒绝）+ 禁止分配超管角色
    assertNoSuperAdminRole(dto.getRoleIds());
    resolveRoles(dto.getRoleIds());
    resolveDept(dto.getDeptId());
    User user = new User();
    user.setUserId(dto.getUserId());
    user.setNickName(dto.getNickName());
    user.setUserType(dto.getUserType());
    user.setEmail(dto.getEmail());
    user.setPhonenumber(dto.getPhonenumber());
    user.setSex(dto.getSex());
    user.setAvatar(dto.getAvatar());
    user.setStatus(dto.getStatus());
    user.setRemark(dto.getRemark());
    user.setDeptId(dto.getDeptId());
    user.setUpdateBy(userName);
    user.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    userMapper.updateById(user);
    // 重新绑定角色/岗位
    userMapper.deleteUserRoles(dto.getUserId());
    userMapper.deleteUserPosts(dto.getUserId());
    bindRoles(dto.getUserId(), dto.getRoleIds());
    bindPosts(dto.getUserId(), dto.getPostIds());
    bumpPasswordVersion(dto.getUserId());
  }

  // 批量写 sys_user_role（单条多值 INSERT，防逐条循环）
  private void bindRoles(Integer userId, List<Integer> roleIds) {
    if (roleIds == null || roleIds.isEmpty()) return;
    userMapper.insertUserRoles(userId, roleIds);
  }

  // 批量写 sys_user_post
  private void bindPosts(Integer userId, List<Integer> postIds) {
    if (postIds == null || postIds.isEmpty()) return;
    userMapper.insertUserPosts(userId, postIds);
  }

  // 解析角色：返回数量必须与入参一致，否则含外租户角色，拒绝（对齐 resolveRoles）
  // 直查角色表（租户插件自动加 tenant_id 过滤）+ del_flag=0，返回同租户存在的角色 id
  private List<Integer> resolveRoles(List<Integer> roleIds) {
    if (roleIds == null || roleIds.isEmpty()) return new ArrayList<>();
    QueryWrapper<Role> qw = new QueryWrapper<>();
    qw.select("role_id").eq("del_flag", "0").in("role_id", roleIds);
    List<Role> rows = roleMapper.selectList(qw);
    if (rows.size() != roleIds.size()) throw new ApiException("存在不属于当前租户的角色，操作被拒绝");
    List<Integer> valid = new ArrayList<>();
    for (Role row : rows) valid.add(row.getRoleId());
    return valid;
  }

  // 解析部门：传了 deptId 就必须属于本租户（selectById 已按租户过滤），否则拒绝（对齐 resolveDept）
  private void resolveDept(Integer deptId) {
    if (deptId == null) return;
    Dept dept = deptMapper.selectById(deptId);
    if (dept == null) throw new ApiException("部门不存在或不属于当前租户");
  }

  // 校验当前租户账号数未超套餐上限（account_count=0 不限；系统租户/多租户关闭不限，对齐 validAccountCount）
  private void validAccountCount(Integer tenantId, int addCount) {
    if (!props.isTenantEnable() || tenantId == null || tenantId == 0) return;
    Tenant tenant = tenantMapper.selectById(tenantId);
    if (tenant == null || tenant.getAccountCount() == null || tenant.getAccountCount() <= 0) return;
    Long current = userMapper.selectCount(new QueryWrapper<User>().eq("tenant_id", tenantId).eq("del_flag", "0"));
    long cur = current == null ? 0 : current;
    if (cur + addCount > tenant.getAccountCount()) {
      throw new ApiException("当前租户账号数已达上限（" + tenant.getAccountCount() + "），无法新增");
    }
  }

  // 超级管理员账号(user_id=1)受保护，禁止停用/改角色/重置密码/删除/编辑（对齐 NestJS assertNotSuperAdminUser）
  private void assertNotSuperAdminUser(Integer userId) {
    if (userId != null && userId == SUPER_ADMIN_USER_ID) throw new ApiException("超级管理员账号受保护，不允许该操作");
  }

  // 禁止经管理接口把超级管理员角色(role_key='admin')授予账号，防绕过角色锚点保护（对齐 NestJS assertNoSuperAdminRole）
  private void assertNoSuperAdminRole(List<Integer> roleIds) {
    if (roleIds == null || roleIds.isEmpty()) return;
    boolean prevIgnore = TenantContext.isIgnore();
    TenantContext.setIgnore(true);
    try {
      Long count = roleMapper.selectCount(new QueryWrapper<Role>().in("role_id", roleIds).eq("role_key", "admin"));
      if (count != null && count > 0) throw new ApiException("超级管理员角色不允许通过该接口分配");
    } finally {
      TenantContext.setIgnore(prevIgnore);
    }
  }

  // 删除用户（软删，对齐 delete）
  public void delete(List<Integer> userIds, String userName) {
    if (userIds == null || userIds.isEmpty()) return;
    // 超管账号(user_id=1)不允许删除（对齐 NestJS）
    if (userIds.contains(SUPER_ADMIN_USER_ID)) throw new ApiException("超级管理员账号不允许删除");
    for (Integer id : userIds) {
      User u = new User();
      u.setUserId(id);
      u.setUpdateBy(userName);
      u.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
      userMapper.updateById(u);
      if (userMapper.deleteById(id) > 0) SysRedisKeys.clearUserSessionCache(redis, id);
    }
  }

  // 批量导入用户（对齐 insert）：逐行校验非空 + 查重 + 加盐哈希，逐行 insert 以走审计填充
  // 导入行可选带 deptId/roleIds/postIds（归属校验后绑定中间表）；先按总行数校验账号配额
  public int insert(List<User> rows, String userName) {
    if (rows == null || rows.isEmpty()) return 0;
    Integer tenantId = TenantContext.get();
    validAccountCount(tenantId == null ? 0 : tenantId, rows.size());
    int created = 0;
    for (User row : rows) {
      if (isBlank(row.getUserName()) || isBlank(row.getPassword()) || isBlank(row.getNickName())) {
        throw new ApiException("用户账号、用户昵称、用户密码不能为空");
      }
      // 查重排除停用同名账号（对齐 NestJS findOneByUsername，停用账号也算占用）
      if (findOneByUsername(row.getUserName()) != null) throw new ApiException("用户账号已存在，请检查");
      // 导入行若带部门/角色/岗位，按单条新增同口径校验归属：含外租户 ID 直接拒绝（不静默丢弃）+ 禁止分配超管角色
      resolveDept(row.getDeptId());
      assertNoSuperAdminRole(row.getRoleIds());
      resolveRoles(row.getRoleIds());
      if (row.getPostIds() != null && !row.getPostIds().isEmpty()) postService.resolvePosts(row.getPostIds());
      User user = new User();
      user.setUserName(row.getUserName());
      user.setNickName(row.getNickName());
      user.setPhonenumber(row.getPhonenumber());
      user.setStatus(isBlank(row.getStatus()) ? "0" : row.getStatus());
      user.setUserType("00");
      user.setSex("0");
      user.setAvatar("");
      user.setEmail(null);
      user.setLoginIp("");
      user.setAllowMultiSession(0);
      // 导入行带 deptId 就用其本租户部门，否则不挂部门
      if (row.getDeptId() != null) user.setDeptId(row.getDeptId());
      user.setSalt("");
      user.setPassword(CryptoUtil.hashPassword(row.getPassword()));
      user.setTenantId(tenantId == null ? 0 : tenantId);
      user.setCreateBy(userName);
      user.setUpdateBy(userName);
      userMapper.insert(user);
      // 导入只建用户、不写角色/岗位关联表（对齐 NestJS insert：roleIds/postIds 仅做归属校验，不落中间表）
      created++;
    }
    return created;
  }

  private boolean isBlank(String s) { return s == null || s.trim().isEmpty(); }

  // 重置密码（对齐 resetPwd）
  public void resetPwd(Integer userId, String password, String userName) {
    assertNotSuperAdminUser(userId);
    User user = userMapper.selectById(userId);
    if (user == null) throw new ApiException("用户不存在或不属于当前租户");
    User upd = new User();
    upd.setUserId(userId);
    upd.setSalt("");
    upd.setPassword(CryptoUtil.hashPassword(password));
    upd.setUpdateBy(userName);
    upd.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    userMapper.updateById(upd);
    bumpPasswordVersion(userId);
  }

  // 改用户状态（对齐 changeStatus）
  public void changeStatus(Integer userId, String status, String userName) {
    assertNotSuperAdminUser(userId);
    User u = new User();
    u.setUserId(userId);
    u.setStatus(status);
    u.setUpdateBy(userName);
    u.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    if (userMapper.updateById(u) > 0 && "1".equals(status)) SysRedisKeys.clearUserSessionCache(redis, userId);
  }

  // 改个人资料（对齐 updataProfile）
  public void updateProfile(UserDto.ReqUpdateSelf dto, Integer userId) {
    User u = new User();
    u.setUserId(userId);
    u.setNickName(dto.getNickName());
    u.setPhonenumber(dto.getPhonenumber());
    u.setEmail(dto.getEmail());
    u.setSex(dto.getSex());
    u.setAvatar(dto.getAvatar());
    u.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    TenantContext.runIgnore(() -> { userMapper.updateById(u); });
  }

  // 改个人密码（对齐 updateSelfPwd）
  public void updateSelfPwd(UserDto.ReqUpdateSelfPwd dto, Integer userId) {
    User user = TenantContext.runIgnore(() -> { return userMapper.selectById(userId); });
    if (user == null) throw new ApiException("用户不存在");
    if (!CryptoUtil.verifyPassword(dto.getOldPassword(), user.getPassword())) {
      throw new ApiException("旧密码错误");
    }
    User upd = new User();
    upd.setUserId(user.getUserId());
    upd.setSalt("");
    upd.setPassword(CryptoUtil.hashPassword(dto.getNewPassword()));
    upd.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    TenantContext.runIgnore(() -> { userMapper.updateById(upd); });
    bumpPasswordVersion(userId);
  }

  // 分配角色（对齐 updateAuthRole）
  @Transactional
  public void updateAuthRole(Integer userId, List<Integer> roleIds, String userName) {
    // 超管账号不允许改角色 + 禁止把超管角色授予他人
    assertNotSuperAdminUser(userId);
    assertNoSuperAdminRole(roleIds);
    User user = userMapper.selectById(userId);
    if (user == null) throw new ApiException("用户不存在或不属于当前租户");
    // 角色数量必须与入参一致，含外租户角色则拒绝（不静默丢弃）
    resolveRoles(roleIds);
    userMapper.deleteUserRoles(userId);
    bindRoles(userId, roleIds);
    User u = new User();
    u.setUserId(userId);
    u.setUpdateBy(userName);
    u.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
    userMapper.updateById(u);
    // 用户角色变更后失效其登录态，使新权限立即生效（不再随旧会话 TTL 继续放行）
    SysRedisKeys.clearUserSessionCache(redis, userId);
  }

  // 全部角色列表（新增/编辑用户下拉，对齐 listAllRoles）
  public List<Role> listAllRoles() {
    QueryWrapper<Role> qw = new QueryWrapper<>();
    qw.eq("del_flag", "0").orderByAsc("role_sort").orderByAsc("create_time");
    return roleMapper.selectList(qw);
  }

  // 查用户角色 id 列表
  public List<Integer> getRoleIds(Integer userId) {
    return userMapper.selectRoleIdsByUserId(userId);
  }

  // 查用户岗位 id 列表
  public List<Integer> getPostIds(Integer userId) {
    return userMapper.selectPostIdsByUserId(userId);
  }

  // 密码版本自增到 2，强制重登（仅 key 存在时；对齐 NestJS set version=2）
  private void bumpPasswordVersion(Integer userId) {
    SysRedisKeys.clearUserSessionCache(redis, userId);
  }
}
