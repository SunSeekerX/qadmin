#include "modules_biz/proxy_pool/TlsFingerprintService.h"

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "common/I18nCatalog.h"
#include "common/RedisUtil.h"
#include "common/DbUtil.h"
#include "modules_biz/proxy_pool/ProxyRedisKeys.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
const char* kTlsCols =
    "id, tenant_id, name, description, ciphers, ecdh_curve, sigalgs, alpn_protocols, min_version, max_version, enable_grease, "
    "cipher_suites_raw, curves_raw, point_formats, signature_algs_raw, supported_versions, key_share_groups, "
    "psk_modes, extensions, is_builtin, status, sort, create_time, update_time, remark";

std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
bool has(const Json::Value& b, const char* k) { return b.isMember(k) && !b[k].isNull(); }

std::string toCompactJson(const Json::Value& v) {
  Json::StreamWriterBuilder b;
  b["indentation"] = "";
  return Json::writeString(b, v);
}

Json::Value parseJsonCol(const drogon::orm::Field& f) {
  if (f.isNull()) return Json::Value(Json::nullValue);
  Json::Value root;
  Json::Reader reader;
  std::string raw = f.as<std::string>();
  if (raw.empty() || !reader.parse(raw, root)) return Json::Value(Json::nullValue);
  return root;
}

Json::Value strOrNull(const drogon::orm::Field& f) {
  return f.isNull() ? Json::Value(Json::nullValue) : Json::Value(f.as<std::string>());
}

Json::Value tlsRowToJson(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["tenantId"] = row["tenant_id"].as<int>();
  o["name"] = row["name"].as<std::string>();
  o["description"] = strOrNull(row["description"]);
  o["ciphers"] = strOrNull(row["ciphers"]);
  o["ecdhCurve"] = strOrNull(row["ecdh_curve"]);
  o["sigalgs"] = strOrNull(row["sigalgs"]);
  o["alpnProtocols"] = parseJsonCol(row["alpn_protocols"]);
  o["minVersion"] = strOrNull(row["min_version"]);
  o["maxVersion"] = strOrNull(row["max_version"]);
  o["enableGrease"] = row["enable_grease"].as<int>();
  o["cipherSuitesRaw"] = parseJsonCol(row["cipher_suites_raw"]);
  o["curvesRaw"] = parseJsonCol(row["curves_raw"]);
  o["pointFormats"] = parseJsonCol(row["point_formats"]);
  o["signatureAlgsRaw"] = parseJsonCol(row["signature_algs_raw"]);
  o["supportedVersions"] = parseJsonCol(row["supported_versions"]);
  o["keyShareGroups"] = parseJsonCol(row["key_share_groups"]);
  o["pskModes"] = parseJsonCol(row["psk_modes"]);
  o["extensions"] = parseJsonCol(row["extensions"]);
  o["isBuiltin"] = row["is_builtin"].as<int>();
  o["status"] = row["status"].as<int>();
  o["sort"] = row["sort"].as<int>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
  o["remark"] = row["remark"].as<std::string>();
  return o;
}

// 写后广播：INCR version + PUBLISH changed（跨后端 reload 契约，逐字对齐 NestJS notifyChanged）
void notifyChanged() {
  long version = RedisUtil::incr(ProxyRedisKeys::kTlsVersionKey);
  RedisUtil::publish(ProxyRedisKeys::kTlsChangedChannel, std::to_string(version));
}

// alpn_protocols JSON 数组 → ALPN wire 格式（每项 1 字节长度前缀 + 字节）
std::vector<unsigned char> buildAlpnWire(const Json::Value& alpn) {
  std::vector<unsigned char> out;
  if (!alpn.isArray()) return out;
  for (const auto& p : alpn) {
    if (!p.isString()) continue;
    std::string s = p.asString();
    if (s.empty() || s.size() > 255) continue;
    out.push_back(static_cast<unsigned char>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
  }
  return out;
}

// TLS 版本字符串 → OpenSSL 版本常量（TLSv1.2/TLSv1.3）
int tlsVersionConst(const std::string& v) {
  if (v == "TLSv1.3") return TLS1_3_VERSION;
  if (v == "TLSv1.2") return TLS1_2_VERSION;
  if (v == "TLSv1.1") return TLS1_1_VERSION;
  if (v == "TLSv1") return TLS1_VERSION;
  return 0;
}

// 阻塞 TCP connect（带超时），成功返回 fd，否则 -1
int tcpConnect(const std::string& host, int port, int timeoutMs, std::string& err) {
  struct addrinfo hints {};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
    err = "DNS 解析失败";
    return -1;
  }
  int fd = -1;
  for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
    fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
    if (fd < 0) continue;
#if !defined(_WIN32)
    struct timeval tv {};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
    close(fd);
#else
    if (connect(fd, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
    closesocket(fd);
#endif
    fd = -1;
  }
  freeaddrinfo(res);
  if (fd < 0) err = "连接超时或被拒绝";
  return fd;
}
}  // namespace

namespace TlsFingerprintService {

Json::Value findAll(const ProxyTenant& tenant) {
  Result r = DbUtil::db()->execSqlSync(std::string("SELECT ") + kTlsCols +
                                       " FROM biz_tls_fingerprint_profile WHERE 1=1" + tenant.tlsReadAndSql() + " ORDER BY sort ASC, id ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(tlsRowToJson(row));
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  return out;
}

Json::Value findById(long id, const ProxyTenant& tenant) {
  Result r = DbUtil::db()->execSqlSync(
      std::string("SELECT ") + kTlsCols + " FROM biz_tls_fingerprint_profile WHERE id = ?" + tenant.tlsReadAndSql(), id);
  if (r.empty()) tenant.notFound();
  return tlsRowToJson(r[0]);
}

Json::Value create(const Json::Value& body, const std::string& userName, const ProxyTenant& tenant) {
  std::string now = DbUtil::utcNow();
  // alpn_protocols 为 json 列：原样写紧凑 JSON（缺失写 NULL）
  std::string alpn = has(body, "alpnProtocols") ? toCompactJson(body["alpnProtocols"]) : "";
  std::string sql =
      "INSERT INTO biz_tls_fingerprint_profile (tenant_id, name, description, ciphers, ecdh_curve, sigalgs, alpn_protocols, "
      "min_version, max_version, is_builtin, status, sort, create_by, update_by, create_time, update_time) VALUES (" +
      std::to_string(tenant.insertId()) + ", " + DbUtil::quote(js(body, "name")) + ", " +
      (has(body, "description") ? DbUtil::quote(js(body, "description")) : std::string("NULL")) + ", " +
      (has(body, "ciphers") ? DbUtil::quote(js(body, "ciphers")) : std::string("NULL")) + ", " +
      (has(body, "ecdhCurve") ? DbUtil::quote(js(body, "ecdhCurve")) : std::string("NULL")) + ", " +
      (has(body, "sigalgs") ? DbUtil::quote(js(body, "sigalgs")) : std::string("NULL")) + ", " +
      (alpn.empty() ? std::string("NULL") : DbUtil::quote(alpn)) + ", " +
      (has(body, "minVersion") ? DbUtil::quote(js(body, "minVersion")) : std::string("NULL")) + ", " +
      (has(body, "maxVersion") ? DbUtil::quote(js(body, "maxVersion")) : std::string("NULL")) +
      ", 0, 1, 0, " + DbUtil::quote(userName) + ", " + DbUtil::quote(userName) + ", " + DbUtil::quote(now) + ", " +
      DbUtil::quote(now) + ")";
  Result r = DbUtil::db()->execSqlSync(sql);
  long id = r.insertId();
  notifyChanged();
  Json::Value out(Json::objectValue);
  out["id"] = id;
  out["message"] = "创建成功";
  return out;
}

void update(long id, const Json::Value& body, const std::string& userName, const ProxyTenant& tenant) {
  if (DbUtil::db()->execSqlSync("SELECT id FROM biz_tls_fingerprint_profile WHERE id = ?" + tenant.andSql(), id).empty()) tenant.notFound();
  std::string sets;
  if (has(body, "name")) sets += "name = " + DbUtil::quote(js(body, "name")) + ", ";
  if (body.isMember("description"))
    sets += "description = " +
            (body["description"].isNull() ? std::string("NULL") : DbUtil::quote(js(body, "description"))) + ", ";
  if (body.isMember("ciphers"))
    sets += "ciphers = " + (body["ciphers"].isNull() ? std::string("NULL") : DbUtil::quote(js(body, "ciphers"))) +
            ", ";
  if (body.isMember("ecdhCurve"))
    sets += "ecdh_curve = " +
            (body["ecdhCurve"].isNull() ? std::string("NULL") : DbUtil::quote(js(body, "ecdhCurve"))) + ", ";
  if (body.isMember("sigalgs"))
    sets += "sigalgs = " + (body["sigalgs"].isNull() ? std::string("NULL") : DbUtil::quote(js(body, "sigalgs"))) +
            ", ";
  if (body.isMember("alpnProtocols"))
    sets += "alpn_protocols = " +
            (body["alpnProtocols"].isNull() ? std::string("NULL") : DbUtil::quote(toCompactJson(body["alpnProtocols"]))) +
            ", ";
  if (body.isMember("minVersion"))
    sets += "min_version = " +
            (body["minVersion"].isNull() ? std::string("NULL") : DbUtil::quote(js(body, "minVersion"))) + ", ";
  if (body.isMember("maxVersion"))
    sets += "max_version = " +
            (body["maxVersion"].isNull() ? std::string("NULL") : DbUtil::quote(js(body, "maxVersion"))) + ", ";
  if (has(body, "status")) sets += "status = " + std::to_string(body["status"].asInt()) + ", ";
  if (has(body, "sort")) sets += "sort = " + std::to_string(body["sort"].asInt()) + ", ";
  sets += "update_by = " + DbUtil::quote(userName) + ", update_time = " + DbUtil::quote(DbUtil::utcNow());
  DbUtil::db()->execSqlSync("UPDATE biz_tls_fingerprint_profile SET " + sets + " WHERE id = " + std::to_string(id) + tenant.andSql());
  notifyChanged();
}

void remove(long id, const std::string& lang, const ProxyTenant& tenant) {
  Result r = DbUtil::db()->execSqlSync("SELECT is_builtin FROM biz_tls_fingerprint_profile WHERE id = ?" + tenant.andSql(), id);
  if (r.empty()) tenant.notFound();
  if (r[0]["is_builtin"].as<int>() == 1) throw ApiException("内置配置不可删除", 500);
  DbUtil::db()->execSqlSync("DELETE FROM biz_tls_fingerprint_profile WHERE id = ?" + tenant.andSql(), id);
  notifyChanged();
}

// 真发 TLS 握手（OpenSSL，直连不经代理）：按 profile 设 cipher/curves/ALPN/版本，回报协商结果
// rejectUnauthorized=false 语义：不因证书失败中断，authorized 由 verify 结果单独报告
Json::Value testProfile(const std::string& host, int port, long profileId, bool hasProfileId, const ProxyTenant& tenant) {
  Json::Value out(Json::objectValue);

  // profileId 0/缺失=默认 TLS；-1=随机启用项；>0=指定
  Json::Value profile(Json::nullValue);
  if (hasProfileId && profileId == -1) {
    Result r = DbUtil::db()->execSqlSync(std::string("SELECT ") + kTlsCols +
                                         " FROM biz_tls_fingerprint_profile WHERE status = 1" + tenant.tlsReadAndSql());
    if (!r.empty()) profile = tlsRowToJson(r[static_cast<size_t>(std::time(nullptr)) % r.size()]);
  } else if (hasProfileId && profileId > 0) {
    profile = findById(profileId, tenant);
  }

  std::string err;
  int fd = tcpConnect(host, port, 10000, err);
  if (fd < 0) {
    out["protocol"] = "error";
    out["cipher"] = "error";
    out["authorized"] = false;
    out["error"] = err;
    return out;
  }

  SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
  if (!ctx) {
#if !defined(_WIN32)
    close(fd);
#else
    closesocket(fd);
#endif
    out["protocol"] = "error";
    out["cipher"] = "error";
    out["authorized"] = false;
    out["error"] = "SSL_CTX_new 失败";
    return out;
  }
  SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, nullptr);  // rejectUnauthorized=false

  if (!profile.isNull()) {
    if (profile.isMember("minVersion") && profile["minVersion"].isString()) {
      int v = tlsVersionConst(profile["minVersion"].asString());
      if (v) SSL_CTX_set_min_proto_version(ctx, v);
    }
    if (profile.isMember("maxVersion") && profile["maxVersion"].isString()) {
      int v = tlsVersionConst(profile["maxVersion"].asString());
      if (v) SSL_CTX_set_max_proto_version(ctx, v);
    }
    // cipher 字符串含 TLS1.3 套件名（set_cipher_list 忽略）+ 1.2 套件（生效）；失败仅记日志不中断
    if (profile.isMember("ciphers") && profile["ciphers"].isString()) {
      if (SSL_CTX_set_cipher_list(ctx, profile["ciphers"].asString().c_str()) != 1)
        std::cerr << "[tls.test] set_cipher_list 部分失败\n";
    }
    if (profile.isMember("ecdhCurve") && profile["ecdhCurve"].isString()) {
      if (SSL_CTX_set1_groups_list(ctx, profile["ecdhCurve"].asString().c_str()) != 1)
        std::cerr << "[tls.test] set1_groups_list 部分失败\n";
    }
    if (profile.isMember("sigalgs") && profile["sigalgs"].isString()) {
      if (SSL_CTX_set1_sigalgs_list(ctx, profile["sigalgs"].asString().c_str()) != 1)
        std::cerr << "[tls.test] set1_sigalgs_list 部分失败\n";
    }
    auto alpnWire = buildAlpnWire(profile["alpnProtocols"]);
    if (!alpnWire.empty()) SSL_CTX_set_alpn_protos(ctx, alpnWire.data(), static_cast<unsigned int>(alpnWire.size()));
  }

  SSL* ssl = SSL_new(ctx);
  SSL_set_fd(ssl, fd);
  SSL_set_tlsext_host_name(ssl, host.c_str());  // SNI
  // hostname 校验仅用于 authorized 报告，不阻断握手
  X509_VERIFY_PARAM* vp = SSL_get0_param(ssl);
  X509_VERIFY_PARAM_set1_host(vp, host.c_str(), 0);

  int rc = SSL_connect(ssl);
  if (rc != 1) {
    unsigned long e = ERR_get_error();
    char ebuf[256] = {0};
    if (e) ERR_error_string_n(e, ebuf, sizeof(ebuf));
    out["protocol"] = "error";
    out["cipher"] = "error";
    out["authorized"] = false;
    out["error"] = e ? std::string(ebuf) : std::string("TLS 握手失败");
  } else {
    const char* proto = SSL_get_version(ssl);
    const SSL_CIPHER* cipher = SSL_get_current_cipher(ssl);
    out["protocol"] = proto ? std::string(proto) : "unknown";
    if (cipher) {
      std::string name = SSL_CIPHER_get_name(cipher);
      const char* std_name = SSL_CIPHER_standard_name(cipher);
      out["cipher"] = name + (std_name ? std::string(" (") + std_name + ")" : "");
    } else {
      out["cipher"] = "unknown";
    }
    out["authorized"] = SSL_get_verify_result(ssl) == X509_V_OK;
    SSL_shutdown(ssl);
  }

  SSL_free(ssl);
  SSL_CTX_free(ctx);
#if !defined(_WIN32)
  close(fd);
#else
  closesocket(fd);
#endif
  return out;
}

}  // namespace TlsFingerprintService
