package com.qadmin.modules.system.sensitiveword

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import jakarta.annotation.PostConstruct
import org.springframework.stereotype.Service

// ========== 纯函数：DFA trie 构建与匹配（对齐 NestJS sensitive_word.service.ts）==========

// trie 节点：children 按字符分支，end 标记到此为一个完整敏感词
private class TrieNode {
    val children = HashMap<Char, TrieNode>()
    var end = false
}

// 由词表构建 DFA trie（空词跳过）
private fun buildTrie(words: List<String>): TrieNode {
    val root = TrieNode()
    for (word in words) {
        if (word.isEmpty()) continue
        var node = root
        for (char in word) {
            node = node.children.getOrPut(char) { TrieNode() }
        }
        node.end = true
    }
    return root
}

// 返回文本命中的敏感词（去重）
private fun matchAll(root: TrieNode, text: String): List<String> {
    val found = LinkedHashSet<String>()
    for (i in text.indices) {
        var node = root
        var j = i
        while (j < text.length && node.children.containsKey(text[j])) {
            node = node.children[text[j]]!!
            j++
            if (node.end) found.add(text.substring(i, j))
        }
    }
    return found.toList()
}

// 将命中的敏感词替换为掩码字符（最长匹配优先）
private fun replaceAll(root: TrieNode, text: String, maskChar: Char): String {
    val chars = text.toCharArray()
    for (i in text.indices) {
        var node = root
        var j = i
        var lastEnd = -1
        while (j < text.length && node.children.containsKey(text[j])) {
            node = node.children[text[j]]!!
            j++
            if (node.end) lastEnd = j
        }
        var k = i
        while (k < lastEnd) {
            chars[k] = maskChar
            k++
        }
    }
    return String(chars)
}

// ========== Service ==========

// 敏感词服务（对标 NestJS SensitiveWordService）。
// L1 进程内 DFA：启用词低频变更，本实例写后即重建；多实例靠各自写或重启自愈（与 NestJS 一致，未接 Pub/Sub）。
// 审计列由 MetaObjectHandler 自动填充；物理删除。
@Service
class SensitiveWordService(private val sensitiveWordMapper: SensitiveWordMapper) {

    // L1 进程内 DFA trie，初始为空，启动后由 reload 填充
    @Volatile
    private var trie: TrieNode = buildTrie(emptyList())

    // 启动时从 DB 重建内存 DFA
    @PostConstruct
    fun init() {
        reload()
    }

    // 从 DB 重建内存 DFA（只取启用 status='0' 的词）
    fun reload() {
        val rows = sensitiveWordMapper.selectList(
            QueryWrapper<SensitiveWordEntity>().select("word").eq("status", "0"),
        )
        trie = buildTrie(rows.mapNotNull { it.word })
    }

    // 返回文本命中的敏感词列表
    fun validate(text: String?): List<String> {
        if (text.isNullOrEmpty()) return emptyList()
        return matchAll(trie, text)
    }

    // 文本是否合规（无敏感词）
    fun isValid(text: String?): Boolean = validate(text).isEmpty()

    // 将敏感词替换为掩码
    fun replace(text: String?, maskChar: Char = '*'): String {
        if (text.isNullOrEmpty()) return text ?: ""
        return replaceAll(trie, text, maskChar)
    }

    // 分页查询（word like / status eq；create_time 升序，对齐 NestJS order）
    fun list(dto: SensitiveWordListDto): Pair<List<SensitiveWordEntity>, Long> {
        val page: Page<SensitiveWordEntity> = dto.toPage()
        val wrapper = buildWrapper(dto)
        if (page.orders().isEmpty()) wrapper.orderByAsc("create_time")
        val result = sensitiveWordMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    private fun buildWrapper(dto: SensitiveWordListDto): QueryWrapper<SensitiveWordEntity> {
        val wrapper = QueryWrapper<SensitiveWordEntity>()
        if (!dto.word.isNullOrBlank()) wrapper.like("word", dto.word)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    // 按 id 查询详情
    fun findById(id: Int): SensitiveWordEntity? = sensitiveWordMapper.selectById(id)

    // word 查重（排除自身）：存在返回该实体
    private fun findByWord(word: String?, excludeId: Int?): SensitiveWordEntity? {
        if (word.isNullOrBlank()) return null
        val wrapper = QueryWrapper<SensitiveWordEntity>().eq("word", word)
        if (excludeId != null) wrapper.ne("id", excludeId)
        return sensitiveWordMapper.selectOne(wrapper.last("limit 1"))
    }

    // 新增（word 查重）；写后重建 DFA
    fun create(entity: SensitiveWordEntity) {
        if (findByWord(entity.word, null) != null) throw ApiException("敏感词已存在，请更换")
        entity.id = null
        sensitiveWordMapper.insert(entity)
        reload()
    }

    // 修改（存在校验 + word 查重排除自身）；写后重建 DFA
    fun update(entity: SensitiveWordEntity) {
        val id = entity.id ?: throw ApiException("缺少编号")
        findById(id) ?: throw ApiException("敏感词不存在")
        if (findByWord(entity.word, id) != null) throw ApiException("敏感词已存在，请更换")
        sensitiveWordMapper.updateById(entity)
        reload()
    }

    // 批量物理删除；删后重建 DFA
    fun delete(ids: List<Int>) {
        if (ids.isEmpty()) return
        sensitiveWordMapper.deleteByIds(ids)
        reload()
    }
}
