package com.qadmin.modules.login;

import java.util.List;
import java.util.Map;

import cn.hutool.captcha.CaptchaUtil;
import cn.hutool.captcha.LineCaptcha;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.IpUtil;
import com.qadmin.common.TenantContext;
import com.qadmin.common.anno.Public;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.login.dto.LoginDto;
import com.qadmin.modules.system.auth.AuthService;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.modules.system.menu.dto.Router;
import com.qadmin.modules.system.tenant.TenantService;
import com.qadmin.modules.system.user.UserService;
import com.qadmin.modules.system.user.entity.User;
import com.qadmin.shared.CryptoUtil;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.validation.Valid;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RestController;

// 登录控制器（对齐 NestJS login.controller.ts）。captchaImage/login/logout 为公开端点
@RestController
public class LoginController {

  private final LoginService loginService;
  private final AuthService authService;
  private final UserService userService;
  private final TenantService tenantService;
  private final RedisService redis;
  private final AppProperties props;

  public LoginController(LoginService loginService, AuthService authService, UserService userService,
                         TenantService tenantService, RedisService redis, AppProperties props) {
    this.loginService = loginService;
    this.authService = authService;
    this.userService = userService;
    this.tenantService = tenantService;
    this.redis = redis;
    this.props = props;
  }

  // 图片验证码（对齐 captchaImage）：登录场景仅在同 IP 失败达阈值后下发，scene=register 强制下发（防滥用）
  // 不需要时返回 {captchaEnabled:false} 不出图；需要时返回 {captchaEnabled:true,img,uuid}
  @Public
  @GetMapping("/captchaImage")
  public LoginDto.ResImageCaptcha captchaImage(
      @org.springframework.web.bind.annotation.RequestParam(value = "scene", required = false) String scene,
      HttpServletRequest request) {
    String ip = IpUtil.getReqIp(request);
    boolean force = "register".equals(scene);
    if (!force && !authService.checkCaptchaRequired(ip)) {
      return LoginDto.ResImageCaptcha.disabled();
    }
    LineCaptcha captcha = CaptchaUtil.createLineCaptcha(115, 38, 4, 8);
    String uuid = java.util.UUID.randomUUID().toString().replace("-", "");
    redis.setEx(SysRedisKeys.captcha(uuid), captcha.getCode(), SysRedisKeys.TTL_CAPTCHA);
    // hutool getImageBase64 返回不含 data: 前缀的 base64，前端 <img :src="'data:image/png;base64,'+img">
    return LoginDto.ResImageCaptcha.of(captcha.getImageBase64(), uuid);
  }

  // 是否需要验证码（同 IP 登录失败达阈值才需要），登录页据此决定是否显示（对齐 checkCaptchaRequired）
  @Public
  @GetMapping("/check-captcha-required")
  public Map<String, Object> checkCaptchaRequired(HttpServletRequest request) {
    String ip = IpUtil.getReqIp(request);
    return Map.of("captchaRequired", authService.checkCaptchaRequired(ip));
  }

  // 用户登录（对齐 login + LocalStrategy）：本地校验 + 验证码 + 租户上下文 → 签发令牌
  @Public
  @PostMapping("/login")
  public Map<String, String> login(@Valid @RequestBody LoginDto.ReqLogin dto,
                                   @RequestHeader(value = "tenant-id", required = false) Integer tenantIdHeader,
                                   HttpServletRequest request) {
    String ip = IpUtil.getReqIp(request);
    try {
      // 多租户开启时：登录必须带合法租户号（tenant-id 头），缺失则拒绝（防串租户登录）
      if (props.isTenantEnable()) {
        if (tenantIdHeader == null) throw BizErrors.bizError("TENANT_MISSING");
        TenantContext.set(tenantIdHeader);
        // 平台超管所在系统租户(0)忽略隔离
        if (tenantIdHeader == 0) TenantContext.setIgnore(true);
        // 校验租户合法（存在/未停用/未过期），停用或过期租户禁止登录拿到 JWT（系统租户 0 内部直接放行）
        tenantService.validTenant(tenantIdHeader);
      } else {
        TenantContext.set(0);
        TenantContext.setIgnore(true);
      }

      // 失败 >= 3 次需校验验证码
      if (authService.checkCaptchaRequired(ip)) {
        authService.checkImgCaptcha(dto.getUuid(), dto.getCode());
      }

      // 本地账号密码校验（按用户名查、仅排除已删、不限状态——停用账号要能区分出来）
      // 先验密码：不存在/密码错 → USER_PASSWORD_ERROR；再判状态：停用 → USER_DISABLED(401)
      // 对齐 NestJS LocalStrategy：先密码后状态，避免把"停用"误报成"密码错误"破坏 errCode 契约
      User user = userService.findByUserNameState(dto.getUsername());
      if (user == null || !CryptoUtil.verifyPassword(dto.getPassword(), user.getPassword())) {
        authService.incrementLoginAttempts(ip);
        throw BizErrors.bizError("USER_PASSWORD_ERROR");
      }
      if (!"0".equals(user.getStatus())) {
        throw BizErrors.bizError("USER_DISABLED");
      }
      authService.resetLoginAttempts(ip);

      return loginService.issueToken(request, user.getUserId());
    } finally {
      TenantContext.clear();
    }
  }

  // 获取用户信息（对齐 getInfo）：返回 {permissions, roles, user}（经 FlatResponse 铺根层）
  @GetMapping("/getInfo")
  public Map<String, Object> getInfo() {
    Integer userId = AuthHolder.userId();
    if (userId == null) throw BizErrors.bizError("SESSION_EXPIRED");
    return loginService.getInfo(userId);
  }

  // 获取用户路由（对齐 getRouters）：DataObj 包成 {data: router[]}
  @GetMapping("/getRouters")
  public DataObj<List<Router>> getRouters() {
    Integer userId = AuthHolder.userId();
    if (userId == null) throw BizErrors.bizError("SESSION_EXPIRED");
    return DataObj.create(loginService.getRouterByUser(userId));
  }

  @PostMapping("/session/heartbeat")
  public DataObj<Map<String, Long>> heartbeat() {
    var user = AuthHolder.get();
    return DataObj.create(Map.of("idleExpireAt", user.getIdleExpireAt(), "maxExpireAt", user.getMaxExpireAt()));
  }

  // 退出登录（对齐 logout）：有 token 就删，没 token 也返回成功
  @Public
  @PostMapping("/logout")
  public Object logout(@RequestHeader(value = "Authorization", required = false) String authorization) {
    if (authorization != null && authorization.startsWith("Bearer ")) {
      loginService.logout(authorization.substring(7));
    }
    return com.qadmin.common.Ok.success();
  }
}
