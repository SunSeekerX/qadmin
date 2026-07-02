import Foundation
import SQLKit
import Vapor

// 敏感词服务 —— 行为对齐 NestJS sys_sensitive_word.service.ts。
// L1 进程内 DFA trie（启用词低频变更，本实例写后即重建；多实例靠各自写或重启自愈）。
// CRUD + 文本检测/替换；sensitive_word 无 tenant_id，不做租户隔离。
// 进程级单例持有 DFA，读写用锁保护。
final class SensitiveWordService: @unchecked Sendable {
    static let shared = SensitiveWordService()

    private let lock = NSLock()
    private var root = TrieNode()
    private var loaded = false

    private init() {}

    // DFA 节点（按 Character 切分，与 NestJS 按 JS 字符切分语义近似：命中整词即可）
    private final class TrieNode {
        var children: [Character: TrieNode] = [:]
        var end = false
    }

    // 首次使用前确保已从 DB 载入（onModuleInit 等价：进程内首个请求触发）
    private func ensureLoaded(_ sql: SQLDatabase) async throws {
        lock.lock()
        let need = !loaded
        lock.unlock()
        if need { try await reload(sql) }
    }

    // 从 DB 重建内存 DFA（启用词）
    func reload(_ sql: SQLDatabase) async throws {
        let rows = try await sql.raw("SELECT word FROM sensitive_word WHERE status = '0'").all()
        let words = rows.compactMap { try? $0.decode(column: "word", as: String.self) }
        let newRoot = SensitiveWordService.buildTrie(words)
        lock.lock()
        root = newRoot
        loaded = true
        lock.unlock()
    }

    // 纯函数：构建 trie
    private static func buildTrie(_ words: [String]) -> TrieNode {
        let rootNode = TrieNode()
        for word in words where !word.isEmpty {
            var node = rootNode
            for char in word {
                if let next = node.children[char] {
                    node = next
                } else {
                    let child = TrieNode()
                    node.children[char] = child
                    node = child
                }
            }
            node.end = true
        }
        return rootNode
    }

    // 返回文本命中的敏感词（去重）
    func validate(_ text: String) -> [String] {
        if text.isEmpty { return [] }
        lock.lock(); let rootNode = root; lock.unlock()
        let chars = Array(text)
        var seen = Set<String>()
        var found: [String] = []
        for i in 0..<chars.count {
            var node = rootNode
            var j = i
            while j < chars.count, let next = node.children[chars[j]] {
                node = next
                j += 1
                if node.end {
                    let word = String(chars[i..<j])
                    if seen.insert(word).inserted { found.append(word) }
                }
            }
        }
        return found
    }

    func isValid(_ text: String) -> Bool {
        validate(text).isEmpty
    }

    // 将命中敏感词替换为掩码
    func replace(_ text: String, maskChar: Character = "*") -> String {
        if text.isEmpty { return text }
        lock.lock(); let rootNode = root; lock.unlock()
        var chars = Array(text)
        for i in 0..<chars.count {
            var node = rootNode
            var j = i
            var lastEnd = -1
            while j < chars.count, let next = node.children[chars[j]] {
                node = next
                j += 1
                if node.end { lastEnd = j }
            }
            if lastEnd > i { for k in i..<lastEnd { chars[k] = maskChar } }
        }
        return String(chars)
    }

    // ========== CRUD ==========

    func list(_ req: Request, _ dto: ReqSysSensitiveWordList) async throws -> (rows: [SysSensitiveWordVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let word = dto.word, !word.isEmpty { whereFrag += " AND word LIKE \(bind: "%\(word)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sensitive_word"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, word, status, create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM sensitive_word
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysSensitiveWordVO.self)
        return (rows, total)
    }

    func findById(_ req: Request, id: Int) async throws -> SysSensitiveWordVO? {
        let query: SQLQueryString = """
            SELECT id, word, status, create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM sensitive_word WHERE id = \(bind: id) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysSensitiveWordVO.self)
    }

    func add(_ req: Request, _ dto: ReqAddSysSensitiveWord, operatorName: String) async throws {
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO sensitive_word (word, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.word), \(bind: dto.status ?? "0"), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await req.sql.raw(insert).all()
        try await reload(req.sql)
    }

    func update(_ req: Request, _ dto: ReqAddSysSensitiveWord, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        guard try await findById(req, id: id) != nil else { throw apiError("敏感词不存在") }
        let update: SQLQueryString = """
            UPDATE sensitive_word SET word = \(bind: dto.word), status = \(bind: dto.status ?? "0"),
                   update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await req.sql.raw(update).all()
        try await reload(req.sql)
    }

    func delete(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sensitive_word WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
        try await reload(req.sql)
    }

    // 文本检测接口（test 端点用，确保 DFA 已载入）
    func test(_ req: Request, text: String) async throws -> SensitiveTestResult {
        try await ensureLoaded(req.sql)
        let words = validate(text)
        return SensitiveTestResult(valid: words.isEmpty, words: words, replaced: replace(text))
    }
}
