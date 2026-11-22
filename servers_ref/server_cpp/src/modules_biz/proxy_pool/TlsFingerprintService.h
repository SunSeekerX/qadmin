// TLS 指纹配置服务 — 对齐 NestJS tls_fingerprint.service.ts（CRUD + 版本广播 + 测试）
// CRUD 落 biz_tls_fingerprint_profile（init.sql 已内置 5 个种子，故 cpp 不再 seed）
// 写后广播变更：INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed（跨后端 reload 契约，逐字一致）
// testProfile：用 OpenSSL（已链 OpenSSL::SSL）真发 TLS 握手，按 profile 设置 cipher/curves/ALPN/版本，回报协商结果
// 注：cpp 为参考后端无代理转发热路径，toTlsConnectOptions/热路径缓存不实现（见 knownGap）；测试为直连握手（不经代理）

#pragma once

#include <json/json.h>

#include <string>
#include "modules_biz/proxy_pool/ProxyTenant.h"

namespace TlsFingerprintService {

// 列表（sort ASC, id ASC）
Json::Value findAll(const ProxyTenant& tenant);
// 详情（不存在返回 null）
Json::Value findById(long id, const ProxyTenant& tenant);
// 创建（is_builtin=0 status=1 sort=0）→ {id}
Json::Value create(const Json::Value& body, const std::string& userName, const ProxyTenant& tenant);
// 更新（含 status/sort）
void update(long id, const Json::Value& body, const std::string& userName, const ProxyTenant& tenant);
// 删除（内置不可删）
void remove(long id, const std::string& lang, const ProxyTenant& tenant);
// 测试：对 host:port 真发 TLS 握手，按 profileId 设置指纹参数。返回 {protocol,cipher,authorized,error?}
Json::Value testProfile(const std::string& host, int port, long profileId, bool hasProfileId, const ProxyTenant& tenant);

}  // namespace TlsFingerprintService
