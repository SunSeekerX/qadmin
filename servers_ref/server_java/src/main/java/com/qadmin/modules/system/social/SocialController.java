package com.qadmin.modules.system.social;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.Public;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.login.LoginService;
import com.qadmin.modules.system.social.dto.SocialDto;
import com.qadmin.modules.system.social.entity.SocialClient;
import com.qadmin.modules.system.social.entity.SocialUserBind;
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

// 社交登录控制器（对齐 NestJS social.controller.ts + 端点 system/social）
// authorize-url / login 为公开端点（无 token 走 @Public）
@RestController
@RequestMapping("system/social")
public class SocialController {

  private final SocialService socialService;
  private final LoginService loginService;

  public SocialController(SocialService socialService, LoginService loginService) {
    this.socialService = socialService;
    this.loginService = loginService;
  }

  // 获取授权跳转地址（对齐 authorizeUrl）
  @Public
  @GetMapping("/authorize-url")
  public DataObj<String> authorizeUrl(@RequestParam("type") String type,
                                      @RequestParam("redirectUri") String redirectUri,
                                      @RequestParam(value = "state", required = false) String state) {
    return DataObj.create(socialService.buildAuthorizeUrl(type, redirectUri, state));
  }

  // 社交登录（对齐 login）：未绑定返回 {data:{bound:false}} 引导账号密码绑定，已绑定签发令牌（根层 token）
  @Public
  @PostMapping("/login")
  public Object login(@RequestBody SocialDto.ReqSocialLogin dto, HttpServletRequest request) {
    Integer userId = socialService.resolveLoginUser(dto.getType(), dto.getCode(), dto.getRedirectUri());
    if (userId == null) return DataObj.create(Map.of("bound", false));
    return loginService.issueTokenForSocial(request, userId);
  }

  // 绑定第三方账号到当前用户（对齐 bind）
  @PostMapping("/bind")
  @RepeatSubmit
  @OperLog(title = "社交账号绑定", businessType = OperLog.BusinessType.GRANT)
  public Object bind(@RequestBody SocialDto.ReqSocialBind dto) {
    socialService.bind(AuthHolder.userId(), dto.getType(), dto.getCode(), dto.getRedirectUri());
    return com.qadmin.common.Ok.success();
  }

  // 解绑第三方账号（对齐 unbind）
  @DeleteMapping("/unbind/{type}")
  public Object unbind(@PathVariable String type) {
    socialService.unbind(AuthHolder.userId(), type);
    return com.qadmin.common.Ok.success();
  }

  // 我的社交绑定列表（对齐 myBinds）
  @GetMapping("/my-binds")
  public DataObj<List<SocialUserBind>> myBinds() {
    return DataObj.create(socialService.myBinds(AuthHolder.userId()));
  }

  // ========== 客户端配置 ==========

  // 分页查询客户端（对齐 clientList）
  @GetMapping("/client/list")
  @RequiresPermissions("system:social-client:query")
  public PageTable clientList(@ModelAttribute SocialDto.ReqClientList query) {
    return socialService.clientList(query);
  }

  // 客户端详情（对齐 clientDetail，编辑回显）
  @GetMapping("/client/{id}")
  @RequiresPermissions("system:social-client:query")
  public DataObj<SocialClient> clientDetail(@PathVariable Integer id) {
    return DataObj.create(socialService.findClientById(id));
  }

  // 新增客户端（对齐 addClient）
  @PostMapping("/client")
  @RepeatSubmit
  @RequiresPermissions("system:social-client:add")
  @OperLog(title = "社交客户端", businessType = OperLog.BusinessType.INSERT)
  public Object addClient(@RequestBody SocialDto.ReqSaveClient dto) {
    dto.setId(null);
    socialService.addClient(dto);
    return com.qadmin.common.Ok.success();
  }

  // 编辑客户端（对齐 updateClient）
  @PutMapping("/client")
  @RepeatSubmit
  @RequiresPermissions("system:social-client:edit")
  @OperLog(title = "社交客户端", businessType = OperLog.BusinessType.UPDATE)
  public Object updateClient(@RequestBody SocialDto.ReqSaveClient dto) {
    socialService.updateClient(dto);
    return com.qadmin.common.Ok.success();
  }

  // 删除客户端（批量，逗号串，对齐 deleteClient）
  @DeleteMapping("/client/{ids}")
  @RequiresPermissions("system:social-client:remove")
  public Object deleteClient(@PathVariable String ids) {
    socialService.deleteClient(splitIds(ids));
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
