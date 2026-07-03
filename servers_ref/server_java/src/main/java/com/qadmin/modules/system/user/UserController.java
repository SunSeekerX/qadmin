package com.qadmin.modules.system.user;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.DataScopeHelper;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.DataScope;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.common.upload.UploadUtil;
import com.qadmin.modules.system.config.ConfigService;
import com.qadmin.modules.system.dict.DictService;
import com.qadmin.modules.system.post.PostService;
import com.qadmin.modules.system.post.entity.Post;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.modules.system.uipref.SysUiPrefService;
import com.qadmin.modules.system.user.dto.UserDto;
import com.qadmin.modules.system.user.entity.User;
import com.qadmin.modules.system.user.excel.UserExcelUtil;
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
import org.springframework.web.multipart.MultipartFile;

// 用户管理控制器（对齐 NestJS user.controller.ts + server_go /system/user）
@RestController
@RequestMapping("system/user")
public class UserController {

  private final UserService userService;
  private final AppProperties props;
  private final DictService dictService;
  private final PostService postService;
  private final SysUiPrefService uiPrefService;
  private final ConfigService configService;
  private final DataScopeHelper dataScopeHelper;

  public UserController(UserService userService, AppProperties props, DictService dictService,
                        PostService postService, SysUiPrefService uiPrefService, ConfigService configService,
                        DataScopeHelper dataScopeHelper) {
    this.userService = userService;
    this.props = props;
    this.dictService = dictService;
    this.postService = postService;
    this.uiPrefService = uiPrefService;
    this.configService = configService;
    this.dataScopeHelper = dataScopeHelper;
  }

  // 数据权限片段：deptAlias='sys_user'(被列用户本部门 dept_dept_id) + userAlias='user2'(创建者 user_id)
  // 对齐 user.controller.ts @DataScope({userAlias:'user2'})，deptAlias 默认 'dept'；片段嵌入 user2 自连接 EXISTS，故 dept 列用外层 sys_user.dept_dept_id 关联
  private String userListDataScopeSql() {
    return dataScopeHelper.buildDeptScopeSql(AuthHolder.get(), "sys_user.dept_dept_id", "user2.user_id");
  }

  // 分页查询用户列表
  @GetMapping("/list")
  @DataScope(userAlias = "user2")
  @RequiresPermissions("system:user:query")
  public PageTable list(@ModelAttribute UserDto.ReqUserList query,
                        @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                        @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return userService.list(query, null, null, userListDataScopeSql());
  }

  // 新增用户取选项（岗位/角色下拉）。注意须声明在 :userId 通配前
  @GetMapping
  @RequiresPermissions({"system:user:add", "system:user:edit"})
  public Map<String, Object> getPostAndRole() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("posts", postService.listAll());
    result.put("roles", userService.listAllRoles());
    return result;
  }

  // 个人分页偏好（挡位配置 + 各位置选择的 pageSize），登录即可访问。须声明在 :userId 通配前
  // 对齐 NestJS GET system/user/pref/pagination：{pageSizes:挡位数组|null, pagination:{位置key:pageSize}}
  @GetMapping("/pref/pagination")
  public Map<String, Object> paginationPref() {
    Integer userId = AuthHolder.userId();
    String configValue = configService.lazyFindByConfigKey("pagination_page_sizes_admin");
    Map<String, Object> result = new LinkedHashMap<>();
    // parsePageSizes 可能返回 null（配置缺失/非法），前端用默认挡位兜底
    result.put("pageSizes", uiPrefService.parsePageSizes(configValue));
    result.put("pagination", uiPrefService.getPagination(userId));
    return result;
  }

  // 保存个人某位置选择的 pageSize。对齐 NestJS PUT system/user/pref/pagination
  @PutMapping("/pref/pagination")
  @RepeatSubmit
  public Object updatePaginationPref(@RequestBody UserDto.ReqUpdatePaginationPref dto) {
    uiPrefService.setPagination(AuthHolder.userId(), dto.getKey(), dto.getSize());
    return com.qadmin.common.Ok.success();
  }

  // 通过 id 查用户信息（编辑回显）。须声明在固定路径之后
  @GetMapping("/{userId}")
  @RequiresPermissions("system:user:query")
  public Map<String, Object> one(@PathVariable Integer userId) {
    User user = userService.userAllInfo(userId);
    if (user == null) throw new ApiException("用户不存在或不属于当前租户");
    List<Integer> postIds = userService.getPostIds(userId);
    List<Integer> roleIds = userService.getRoleIds(userId);
    Map<String, Object> data = new LinkedHashMap<>();
    data.put("user", user);
    data.put("postIds", postIds);
    data.put("roleIds", roleIds);
    data.put("posts", postService.listAll());
    data.put("roles", userService.listAllRoles());
    return data;
  }

  // 查用户被分配的角色和角色列表（authRole 回显）
  @GetMapping("/authRole/{userId}")
  @RequiresPermissions("system:user:edit")
  public Map<String, Object> authRole(@PathVariable Integer userId) {
    List<Role> all = userService.listAllRoles();
    List<Integer> ownRoleIds = userService.getRoleIds(userId);
    for (Role r : all) r.setFlag(ownRoleIds.contains(r.getRoleId()));
    User user = userService.findById(userId);
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("roles", all);
    result.put("user", user);
    return result;
  }

  // 新增用户
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:user:add")
  public Object add(@Valid @RequestBody UserDto.ReqAddUser dto) {
    User exist = userService.findByUserNameState(dto.getUserName());
    if (exist != null) throw new ApiException("该用户名已存在，请更换");
    // postIds 归属校验：过滤掉不存在/跨租户的岗位，防止越权绑定
    dto.setPostIds(postService.resolvePosts(dto.getPostIds()));
    userService.addUser(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑用户
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:user:edit")
  public Object update(@RequestBody UserDto.ReqUpdateUser dto) {
    // postIds 归属校验：过滤掉不存在/跨租户的岗位，防止越权绑定
    dto.setPostIds(postService.resolvePosts(dto.getPostIds()));
    userService.updateUser(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除用户（批量，逗号串）
  @DeleteMapping("/{userIds}")
  @RequiresPermissions("system:user:remove")
  public Object delete(@PathVariable String userIds) {
    List<Integer> ids = splitIds(userIds);
    userService.delete(ids, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 重置密码
  @PutMapping("/resetPwd")
  @RepeatSubmit
  @RequiresPermissions("system:user:resetPwd")
  public Object resetPwd(@RequestBody UserDto.ReqResetPwd dto) {
    userService.resetPwd(dto.getUserId(), dto.getPassword(), AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 分配角色
  @PutMapping("/authRole")
  @RepeatSubmit
  @RequiresPermissions("system:user:edit")
  public Object updateAuthRole(@ModelAttribute UserDto.ReqUpdateAuthRole dto) {
    List<Integer> roleIds = splitIds(dto.getRoleIds());
    userService.updateAuthRole(dto.getUserId(), roleIds, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 改用户状态
  @PutMapping("/changeStatus")
  @RepeatSubmit
  @RequiresPermissions("system:user:edit")
  public Object changeStatus(@RequestBody UserDto.ReqChangeStatus dto) {
    userService.changeStatus(dto.getUserId(), dto.getStatus(), AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 个人资料（postGroup/roleGroup = 用户岗位名/角色名 顿号拼接，对齐 NestJS profile）
  @GetMapping("/profile")
  public Map<String, Object> profile() {
    Integer userId = AuthHolder.userId();
    User user = userService.userAllInfo(userId);
    if (user == null) throw new ApiException("获取用户信息失败");
    // 岗位名拼接：用户岗位 id ∩ 全部岗位
    List<Integer> ownPostIds = userService.getPostIds(userId);
    List<String> postNames = new ArrayList<>();
    for (Post post : postService.listAll()) {
      if (ownPostIds.contains(post.getPostId())) postNames.add(post.getPostName());
    }
    // 角色名拼接：用户角色 id ∩ 全部角色
    List<Integer> ownRoleIds = userService.getRoleIds(userId);
    List<String> roleNames = new ArrayList<>();
    for (Role role : userService.listAllRoles()) {
      if (ownRoleIds.contains(role.getRoleId())) roleNames.add(role.getRoleName());
    }
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("user", user);
    result.put("postGroup", String.join("、", postNames));
    result.put("roleGroup", String.join("、", roleNames));
    return result;
  }

  // 改个人资料
  @PutMapping("/profile")
  @RepeatSubmit
  public Object updateProfile(@RequestBody UserDto.ReqUpdateSelf dto) {
    userService.updateProfile(dto, AuthHolder.userId());
    return com.qadmin.common.Ok.success();
  }

  // 改个人密码
  @PutMapping("/profile/updatePwd")
  @RepeatSubmit
  public Object updateSelfPwd(@ModelAttribute UserDto.ReqUpdateSelfPwd dto) {
    userService.updateSelfPwd(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 上传头像，字段名 avatarfile，落盘后写入个人资料 avatar，返回 {imgUrl}
  @PostMapping("/profile/avatar")
  @RepeatSubmit
  public Object avatar(@RequestParam("avatarfile") MultipartFile avatarfile) {
    String imgUrl = UploadUtil.saveAndGetUrl(avatarfile, props.getUploadPath());
    UserDto.ReqUpdateSelf dto = new UserDto.ReqUpdateSelf();
    dto.setAvatar(imgUrl);
    userService.updateProfile(dto, AuthHolder.userId());
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("imgUrl", imgUrl);
    return DataObj.create(result);
  }

  // 导出用户（xlsx，status 字典翻译）。@Keep 自写响应流
  @PostMapping("/export")
  @RepeatSubmit
  @DataScope(userAlias = "user2")
  @RequiresPermissions("system:user:export")
  @Keep
  @OperLog(title = "用户管理", businessType = OperLog.BusinessType.EXPORT, isSaveResponseData = false)
  public void export(@ModelAttribute UserDto.ReqUserList query,
                     @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                     @RequestParam(value = "params[endTime]", required = false) String endTime,
                     HttpServletResponse response) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    // 导出取全量（大页）
    query.setPageNum(1L);
    query.setPageSize(10000L);
    @SuppressWarnings("unchecked")
    List<User> rows = (List<User>) userService.list(query, null, null, userListDataScopeSql()).getRows();
    UserExcelUtil.export(response, rows, dictService.getDictDataByDictType("sys_normal_disable"));
  }

  // 下载导入模板（xlsx）。@Keep 自写响应流
  @PostMapping("/importTemplate")
  @RequiresPermissions("system:user:import")
  @Keep
  public void importTemplate(HttpServletResponse response) {
    UserExcelUtil.importTemplate(response);
  }

  // 导入用户数据（xlsx，字段名 file）
  @PostMapping("/importData")
  @RepeatSubmit
  @RequiresPermissions("system:user:import")
  public Object importData(@RequestParam("file") MultipartFile file) {
    if (file == null || file.isEmpty()) throw new ApiException("请选择导入文件");
    List<User> rows = UserExcelUtil.parseImport(file);
    userService.insert(rows, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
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
