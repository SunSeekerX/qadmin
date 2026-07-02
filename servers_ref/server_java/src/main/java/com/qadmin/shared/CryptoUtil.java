package com.qadmin.shared;

import org.springframework.security.crypto.bcrypt.BCrypt;

// 密码：纯 bcrypt（对齐 NestJS），salt 字段留空
public final class CryptoUtil {

  private CryptoUtil() {}

  // 加密：bcrypt hash
  public static String hashPassword(String rawPassword) {
    return BCrypt.hashpw(rawPassword, BCrypt.gensalt());
  }

  // 校验：bcrypt checkpw
  public static boolean verifyPassword(String rawPassword, String storedHash) {
    if (storedHash == null) return false;
    try {
      return BCrypt.checkpw(rawPassword, storedHash);
    } catch (Exception e) {
      return false;
    }
  }
}
