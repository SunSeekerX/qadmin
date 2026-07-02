package com.qadmin.modules.system.sensitive_word;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.sensitive_word.dto.SensitiveWordDto;
import com.qadmin.modules.system.sensitive_word.entity.SensitiveWord;
import com.qadmin.modules.system.sensitive_word.mapper.SensitiveWordMapper;
import jakarta.annotation.PostConstruct;
import org.springframework.stereotype.Service;

// 敏感词领域服务（对齐 NestJS sensitive_word.service.ts）
// L1 进程内 DFA trie：启用词低频变更，本实例写后即重建；多实例靠各自写或重启自愈（全局共享，不隔离租户）
@Service
public class SensitiveWordService {

  private final SensitiveWordMapper sensitiveWordMapper;

  // DFA trie 根节点，volatile 保证写后重建对其他线程可见（整树原子替换，匹配读快照）
  private volatile TrieNode trie = buildTrie(new ArrayList<>());

  public SensitiveWordService(SensitiveWordMapper sensitiveWordMapper) {
    this.sensitiveWordMapper = sensitiveWordMapper;
  }

  // ========== 纯函数：DFA trie 构建与匹配（对齐 NestJS buildTrie/matchAll/replaceAll）==========

  // trie 节点：children 按字符索引子节点，end 标记一个词到此结束
  private static class TrieNode {
    final Map<Character, TrieNode> children = new HashMap<>();
    boolean end = false;
  }

  // 由敏感词列表构建 trie
  private static TrieNode buildTrie(List<String> words) {
    TrieNode root = new TrieNode();
    for (String word : words) {
      if (word == null || word.isEmpty()) continue;
      TrieNode node = root;
      for (int i = 0; i < word.length(); i++) {
        char ch = word.charAt(i);
        node = node.children.computeIfAbsent(ch, k -> new TrieNode());
      }
      node.end = true;
    }
    return root;
  }

  // 返回文本命中的敏感词（去重，保持首次命中顺序）
  private static List<String> matchAll(TrieNode root, String text) {
    Set<String> found = new LinkedHashSet<>();
    for (int i = 0; i < text.length(); i++) {
      TrieNode node = root;
      int j = i;
      while (j < text.length() && node.children.containsKey(text.charAt(j))) {
        node = node.children.get(text.charAt(j));
        j++;
        if (node.end) found.add(text.substring(i, j));
      }
    }
    return new ArrayList<>(found);
  }

  // 将命中的敏感词替换为掩码字符（最长匹配，对齐 NestJS lastEnd 逻辑）
  private static String replaceAll(TrieNode root, String text, char maskChar) {
    char[] chars = text.toCharArray();
    for (int i = 0; i < text.length(); i++) {
      TrieNode node = root;
      int j = i;
      int lastEnd = -1;
      while (j < text.length() && node.children.containsKey(text.charAt(j))) {
        node = node.children.get(text.charAt(j));
        j++;
        if (node.end) lastEnd = j;
      }
      for (int k = i; k < lastEnd; k++) chars[k] = maskChar;
    }
    return new String(chars);
  }

  // ========== L1 重建与过滤能力 ==========

  // 启动时从 DB 重建内存 DFA（对齐 onModuleInit → reload）
  @PostConstruct
  public void reload() {
    QueryWrapper<SensitiveWord> qw = new QueryWrapper<>();
    qw.select("word").eq("status", "0");
    List<String> words = new ArrayList<>();
    for (SensitiveWord row : sensitiveWordMapper.selectList(qw)) words.add(row.getWord());
    this.trie = buildTrie(words);
  }

  // 返回文本命中的敏感词列表（对齐 validate）
  public List<String> validate(String text) {
    if (text == null || text.isEmpty()) return new ArrayList<>();
    return matchAll(this.trie, text);
  }

  // 文本是否合规（无敏感词，对齐 isValid）
  public boolean isValid(String text) {
    return validate(text).isEmpty();
  }

  // 将敏感词替换为掩码（对齐 replace，默认掩码 '*'）
  public String replace(String text) {
    if (text == null || text.isEmpty()) return text;
    return replaceAll(this.trie, text, '*');
  }

  // ========== CRUD ==========

  // 新增或编辑敏感词（编辑时校验存在；写后重建 L1，对齐 add/update）
  public void addOrUpdate(SensitiveWordDto.ReqSaveSensitiveWord dto, String userName) {
    SensitiveWord word = new SensitiveWord();
    word.setWord(dto.getWord());
    word.setStatus(dto.getStatus());
    word.setRemark(dto.getRemark());
    if (dto.getId() != null) {
      SensitiveWord exist = sensitiveWordMapper.selectById(dto.getId());
      if (exist == null) throw new ApiException("敏感词不存在");
      word.setId(dto.getId());
      word.setUpdateBy(userName);
      word.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      sensitiveWordMapper.updateById(word);
    } else {
      word.setCreateBy(userName);
      word.setUpdateBy(userName);
      sensitiveWordMapper.insert(word);
    }
    reload();
  }

  // 分页查询（对齐 list，按 create_time 升序）
  public PageTable list(SensitiveWordDto.ReqSensitiveWordList query) {
    QueryWrapper<SensitiveWord> qw = new QueryWrapper<>();
    if (query.getWord() != null && !query.getWord().isEmpty()) qw.like("word", query.getWord());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<SensitiveWord> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<SensitiveWord> result = sensitiveWordMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过 id 查敏感词（对齐 findById）
  public SensitiveWord findById(Integer id) {
    return sensitiveWordMapper.selectById(id);
  }

  // 删除敏感词（物理删，批量，写后重建 L1，对齐 delete）
  public void delete(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    sensitiveWordMapper.deleteByIds(idArr);
    reload();
  }
}
