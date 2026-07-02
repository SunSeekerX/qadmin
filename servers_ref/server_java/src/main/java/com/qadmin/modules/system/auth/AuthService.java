package com.qadmin.modules.system.auth;

import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.springframework.stereotype.Service;

// 认证辅助服务（对齐 NestJS auth.service.ts）：登录失败限流 + 验证码校验
@Service
public class AuthService {

  private final RedisService redis;

  public AuthService(RedisService redis) {
    this.redis = redis;
  }

  // 是否需要验证码（失败次数 >= 3）。对齐 checkCaptchaRequired
  public boolean checkCaptchaRequired(String ip) {
    String attempts = redis.get(SysRedisKeys.adminLoginAttempts(ip));
    int n = 0;
    if (attempts != null && !attempts.isEmpty()) {
      try { n = Integer.parseInt(attempts); } catch (NumberFormatException ignored) {}
    }
    return n >= 3;
  }

  // 记录登录失败次数（incr + 续期）。对齐 incrementLoginAttempts
  public void incrementLoginAttempts(String ip) {
    String key = SysRedisKeys.adminLoginAttempts(ip);
    redis.incr(key);
    redis.expire(key, SysRedisKeys.TTL_LOGIN_ATTEMPTS);
  }

  // 清除登录失败次数。对齐 resetLoginAttempts
  public void resetLoginAttempts(String ip) {
    redis.delete(SysRedisKeys.adminLoginAttempts(ip));
  }

  // 校验图片验证码（大小写不敏感，命中即删）。对齐 checkImgCaptcha
  public void checkImgCaptcha(String uuid, String code) {
    if (uuid == null || code == null) throw BizErrors.bizError("CAPTCHA_ERROR");
    String stored = redis.get(SysRedisKeys.captcha(uuid));
    if (stored == null || stored.isEmpty() || !code.equalsIgnoreCase(stored)) {
      throw BizErrors.bizError("CAPTCHA_ERROR");
    }
    redis.delete(SysRedisKeys.captcha(uuid));
  }
}
