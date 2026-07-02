package com.qadmin.common;

// 敏感值掩码工具（对齐 NestJS sensitive.ts isMaskedOrEmpty）
// 出参打码后，编辑提交可能回传打码值(纯 * 串)或留空：此时视为"不修改"，update 应保持原值不覆盖
public final class Sensitive {
  private Sensitive() {}

  // 空、null 或纯 * 串视为掩码占位，update 时应保留原值
  public static boolean isMaskedOrEmpty(String value) {
    if (value == null || value.isEmpty()) return true;
    for (int i = 0; i < value.length(); i++) if (value.charAt(i) != '*') return false;
    return true;
  }
}
