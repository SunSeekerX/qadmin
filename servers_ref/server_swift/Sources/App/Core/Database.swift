import MySQLKit
import Vapor

// MySQL 连接池（MySQLKit + SQLKit raw SQL，无 Fluent）。挂在 Application.storage，供 service 取 SQLDatabase。
// 行映射：查询里显式用 `AS camelCase` 别名对齐 Codable struct 字段，避免依赖解码器命名策略，确定性最高。
extension Application {
    private struct MySQLPoolKey: StorageKey {
        typealias Value = EventLoopGroupConnectionPool<MySQLConnectionSource>
    }

    var mysqlPool: EventLoopGroupConnectionPool<MySQLConnectionSource>? {
        get { storage[MySQLPoolKey.self] }
        set { storage[MySQLPoolKey.self] = newValue }
    }

    // SQLDatabase 句柄（service 用 .raw(...) 执行查询）
    var sql: SQLDatabase {
        guard let pool = mysqlPool else { fatalError("MySQL 连接池未初始化（见 configure.swift）") }
        return pool.database(logger: logger).sql()
    }
}

extension Request {
    var sql: SQLDatabase {
        application.sql
    }
}
