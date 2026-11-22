#pragma once

#include <optional>
#include <string>
#include <utility>

#include "common/I18nCatalog.h"

// 不可变的请求租户；无 owner 仅供内部全库缓存和调度使用。
struct ProxyTenant {
  const std::optional<int> id;
  const std::string lang;

  explicit ProxyTenant(std::optional<int> owner = std::nullopt, std::string language = "")
      : id(owner), lang(language.empty() ? Env::get().i18nDefaultLang : std::move(language)) {}

  std::string andSql(const std::string& alias = "") const {
    if (!Env::get().tenantEnable || !id) return "";
    return " AND " + (alias.empty() ? "" : alias + ".") + "tenant_id = " + std::to_string(*id);
  }

  int insertId() const {
    if (!Env::get().tenantEnable) return 0;
    if (!id) throw I18n::bizError("TENANT_MISSING", lang);
    return *id;
  }

  std::string configAndSql() const { return " AND tenant_id = " + std::to_string(insertId()); }

  std::string tlsReadAndSql() const {
    if (!Env::get().tenantEnable || !id) return "";
    return " AND (tenant_id = " + std::to_string(*id) + " OR (tenant_id = 0 AND is_builtin = 1))";
  }

  [[noreturn]] void notFound() const { throw I18n::bizError("NOT_FOUND", lang); }
};
