// 敏感词服务 — 行为对齐 NestJS sys_sensitive_word.service.ts
// L1 进程内 DFA trie（启用词低频变更，本实例写后即重建）；CRUD + 文本检测/替换
// 非租户表，raw SQL

#pragma once

#include <json/json.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

class SensitiveWordService {
 public:
  // 单例（控制器各 handler 共享同一 DFA）
  static SensitiveWordService& instance();

  // 从 DB 重建内存 DFA（启用词）
  void reload();

  // 返回文本命中的敏感词（去重）
  std::vector<std::string> validate(const std::string& text);
  // 将命中敏感词替换为掩码
  std::string replace(const std::string& text, char maskChar = '*');

  // CRUD
  void add(const Json::Value& body, const std::string& userName);
  void update(const Json::Value& body, const std::string& userName);
  void remove(const std::vector<long>& ids);
  Json::Value list(const std::string& word, const std::string& status, long skip, long take);
  Json::Value findById(long id);

 private:
  SensitiveWordService() { reload(); }

  // DFA 节点（按 UTF-8 字节切分，与 NestJS 按 JS 字符切分语义近似：命中整词即可）
  struct TrieNode {
    std::map<std::string, std::unique_ptr<TrieNode>> children;
    bool end = false;
  };
  std::unique_ptr<TrieNode> root_;

  // UTF-8 文本切成字符（码点）序列
  static std::vector<std::string> toChars(const std::string& text);
};
