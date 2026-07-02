// 扩展名 → MIME 映射（仅覆盖上传白名单 + 常见类型，对齐前端可识别）
// Drogon HttpFile::getContentType() 返回枚举无公开转字符串接口，故按扩展名推导 mime 存库/回传
// 白名单外回退 application/octet-stream

#pragma once

#include <algorithm>
#include <cctype>
#include <map>
#include <string>

namespace MimeUtil {

// 取扩展名（小写，不含点）；无扩展名返回空
inline std::string lowerExt(const std::string& name) {
  size_t slash = name.find_last_of("/\\");
  std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
  size_t dot = base.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return "";
  std::string ext = base.substr(dot + 1);
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
  return ext;
}

inline std::string fromExt(const std::string& ext) {
  static const std::map<std::string, std::string> kMap = {
      {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"png", "image/png"}, {"gif", "image/gif"},
      {"webp", "image/webp"}, {"bmp", "image/bmp"}, {"ico", "image/x-icon"}, {"pdf", "application/pdf"},
      {"doc", "application/msword"},
      {"docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document"},
      {"xls", "application/vnd.ms-excel"},
      {"xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"},
      {"ppt", "application/vnd.ms-powerpoint"},
      {"pptx", "application/vnd.openxmlformats-officedocument.presentationml.presentation"},
      {"csv", "text/csv"}, {"txt", "text/plain"}, {"zip", "application/zip"}};
  auto it = kMap.find(ext);
  return it == kMap.end() ? "application/octet-stream" : it->second;
}

// 按文件名推导 mime
inline std::string fromFileName(const std::string& name) { return fromExt(lowerExt(name)); }

}  // namespace MimeUtil
