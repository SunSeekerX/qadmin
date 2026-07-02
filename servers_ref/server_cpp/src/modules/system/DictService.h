// 字典服务 — 行为对齐 NestJS sys_dict.service.ts（raw SQL，字典数据读穿透缓存）
// 非租户表（继承 BaseEntity 无 tenant_id），不做租户过滤
// 字典类型 sys_dict_type，字典数据 sys_dict_data（程序关联 dict_type_dict_id）；删类型前校验无数据值

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class DictService {
 public:
  // ===== 字典类型 =====
  void addOrUpdateType(const Json::Value& body, const std::string& userName);
  Json::Value typeList(const std::string& dictName, const std::string& dictType, const std::string& status, long skip,
                       long take);
  // 全部字典类型（optionselect 下拉用，无分页）
  Json::Value typeAll();
  Json::Value findTypeById(long dictId);
  // 删除类型（存在字典值则抛异常）
  void deleteTypes(const std::vector<long>& dictIds);

  // ===== 字典数据 =====
  void addOrUpdateData(const Json::Value& body, const std::string& userName);
  Json::Value dataList(const std::string& dictType, const std::string& dictLabel, const std::string& status, long skip,
                       long take);
  Json::Value findDataById(long dictCode);
  void deleteData(const std::vector<long>& dictCodes);
  // 按字典类型取启用字典数据（读穿透缓存，前端 useDict 用）
  Json::Value getDictDataByDictType(const std::string& dictType);
  // 清缓存（SCAN 删 qadmin:sys:dict:*）
  void refreshCache();

 private:
  // 类型键名是否已存在
  bool existsByDictType(const std::string& dictType, long excludeDictId);
  // 同类型下数据键值是否已存在
  bool existsByTypeValue(const std::string& dictType, const std::string& dictValue, long excludeDictCode);
};
