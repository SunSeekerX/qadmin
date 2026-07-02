// Excel 导出的 HTTP/字典助手 — 复用 ExcelService 产出 XLSX 并封装为 attachment 下载响应
// 字典解析器统一走 DictService.getDictDataByDictType（对齐 NestJS export 的 getDictData 注入）

#pragma once

#include <drogon/HttpResponse.h>
#include <json/json.h>

#include <functional>
#include <string>
#include <vector>

#include "modules/common/ExcelService.h"
#include "modules/system/DictService.h"

namespace ExcelHttp {

// 统一字典解析器：dictType → Excel::DictItem 列表（读 DictService 缓存/DB）
inline std::function<std::vector<Excel::DictItem>(const std::string&)> dictResolver() {
  return [](const std::string& dictType) {
    DictService dict;
    Json::Value arr = dict.getDictDataByDictType(dictType);
    std::vector<Excel::DictItem> items;
    if (arr.isArray())
      for (const auto& d : arr)
        items.push_back({d.get("dictValue", "").asString(), d.get("dictLabel", "").asString()});
    return items;
  };
}

// XLSX 字节串 → attachment 下载响应（filename 已是 ascii 安全的 *.xlsx）
inline drogon::HttpResponsePtr download(std::string xlsx, const std::string& filename) {
  auto resp = drogon::HttpResponse::newHttpResponse();
  resp->setStatusCode(drogon::k200OK);
  resp->setContentTypeString("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet");
  resp->addHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  resp->setBody(std::move(xlsx));
  return resp;
}

}  // namespace ExcelHttp
