import Redis
import SQLKit
import Vapor

// 字典服务（类型 CRUD + 数据 CRUD + 按类型缓存数据 + 缓存失效）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_dict.service.ts：
//   - getDictDataByDictType：GET 命中 JSON 反序列化返回；未命中 innerJoin 查 DB（排除停用类型/数据）回填 SET（TTL dictCache）
//   - 类型排重(findByDictType)、删类型前校验无字典数据、数据键值排重(getDictDataByTypeOrValue)
//   - refreshCache：SCAN match dictPattern 批量 del
// 字典全局共享，不隔离租户（对齐 NestJS：SysDictType/SysDictData 非 TenantBaseEntity）。
enum DictMgmtService {
    // ===== 字典类型列表 =====
    static func typeList(_ req: Request, _ dto: ReqSysDictTypeList) async throws -> (rows: [SysDictTypeVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let dictName = dto.dictName, !dictName.isEmpty { whereFrag += " AND dict_name LIKE \(bind: "%\(dictName)%")" }
        if let dictType = dto.dictType, !dictType.isEmpty { whereFrag += " AND dict_type LIKE \(bind: "%\(dictType)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND create_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND create_time <= \(bind: utc)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_dict_type"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT dict_id AS dictId, dict_name AS dictName, dict_type AS dictType, status,
                   create_by AS createBy, create_time AS createTime, remark
            FROM sys_dict_type
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysDictTypeVO.self)
        return (rows, total)
    }

    // 全部字典类型（optionselect 下拉，对齐 typeList 无条件查询）
    static func typeOptionSelect(_ req: Request) async throws -> [SysDictTypeVO] {
        let (rows, _) = try await typeList(req, ReqSysDictTypeList(pageNum: nil, pageSize: nil, dictName: nil, dictType: nil, status: nil, params: nil))
        return rows
    }

    static func findTypeById(_ req: Request, dictId: Int) async throws -> SysDictTypeVO? {
        let query: SQLQueryString = """
            SELECT dict_id AS dictId, dict_name AS dictName, dict_type AS dictType, status,
                   create_by AS createBy, create_time AS createTime, remark
            FROM sys_dict_type WHERE dict_id = \(bind: dictId) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysDictTypeVO.self)
    }

    // ===== 新增/编辑字典类型（dict_type 排重） =====
    static func addOrUpdateType(_ req: Request, _ dto: ReqAddSysDictType, operatorName: String) async throws {
        let sql = req.sql
        if try await existsDictType(sql, dictType: dto.dictType, excludeId: dto.dictId) {
            throw apiError("该字典类型已存在，请更换")
        }
        let now = utcNowString()
        if let dictId = dto.dictId {
            var update: SQLQueryString = "UPDATE sys_dict_type SET dict_name = \(bind: dto.dictName), dict_type = \(bind: dto.dictType), status = \(bind: dto.status ?? "0"), update_by = \(bind: operatorName), update_time = \(bind: now)"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE dict_id = \(bind: dictId)"
            _ = try await sql.raw(update).all()
        } else {
            let insert: SQLQueryString = """
                INSERT INTO sys_dict_type (dict_name, dict_type, status, create_by, update_by, create_time, update_time, remark)
                VALUES (\(bind: dto.dictName), \(bind: dto.dictType), \(bind: dto.status ?? "0"),
                        \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
                """
            _ = try await sql.raw(insert).all()
        }
    }

    // ===== 删除字典类型（存在字典数据则拒删） =====
    static func deleteTypes(_ req: Request, dictIds: [Int]) async throws {
        if dictIds.isEmpty { return }
        let sql = req.sql
        var errorNames: [String] = []
        for dictId in dictIds {
            guard try await findTypeById(req, dictId: dictId) != nil else { continue }
            let cntQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_dict_data WHERE dict_type_dict_id = \(bind: dictId)"
            let cnt = try await sql.raw(cntQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
            if cnt > 0 { errorNames.append(String(dictId)) }
        }
        if !errorNames.isEmpty {
            throw apiError("字典编号为\(errorNames.joined(separator: "、"))的字典存在字典值，请先删除字典值")
        }
        var del: SQLQueryString = "DELETE FROM sys_dict_type WHERE dict_id IN ("
        del += SqlUtil.inList(dictIds)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    // ===== 按 dictType 取字典数据（排除停用类型/数据），缓存回填 =====
    static func getDictDataByDictType(_ req: Request, dictType: String) async throws -> [SysDictDataVO] {
        let redis = req.application.redis
        if let cached = try await redis.get(RedisKey(RedisKeys.dict(dictType)), as: String.self).get(),
           let data = cached.data(using: .utf8),
           let list = try? JSONDecoder().decode([SysDictDataVO].self, from: data) {
            return list
        }
        let query: SQLQueryString = """
            SELECT d.dict_data AS dictCode, d.dict_sort AS dictSort, d.dict_label AS dictLabel, d.dict_value AS dictValue,
                   d.css_class AS cssClass, d.list_class AS listClass, d.is_default AS isDefault, d.status,
                   d.create_by AS createBy, d.create_time AS createTime, d.remark
            FROM sys_dict_data d
            INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id AND t.status = '0' AND t.dict_type = \(bind: dictType)
            WHERE d.status = '0'
            ORDER BY d.dict_sort ASC
            """
        let rows = try await req.sql.raw(query).all(decoding: SysDictDataVO.self)
        if let json = try? JSONEncoder().encode(rows), let str = String(data: json, encoding: .utf8) {
            _ = try await redis.set(RedisKey(RedisKeys.dict(dictType)), to: str, onCondition: .none, expiration: .seconds(RedisKeyTTL.dictCache)).get()
        }
        return rows
    }

    // ===== 字典数据列表（按类型，分页） =====
    static func dataList(_ req: Request, _ dto: ReqSysDictDataList) async throws -> (rows: [SysDictDataVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE t.dict_type = \(bind: dto.dictType)"
        if let status = dto.status, !status.isEmpty { whereFrag += " AND d.status = \(bind: status)" }
        if let dictLabel = dto.dictLabel, !dictLabel.isEmpty { whereFrag += " AND d.dict_label LIKE \(bind: "%\(dictLabel)%")" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_dict_data d INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT d.dict_data AS dictCode, d.dict_sort AS dictSort, d.dict_label AS dictLabel, d.dict_value AS dictValue,
                   d.css_class AS cssClass, d.list_class AS listClass, d.is_default AS isDefault, d.status,
                   d.create_by AS createBy, d.create_time AS createTime, d.remark
            FROM sys_dict_data d
            INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY d.dict_sort ASC, d.create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysDictDataVO.self)
        return (rows, total)
    }

    // 通过 dictCode 查字典数据（含所属 dictType，编辑回显）
    static func findDataByCode(_ req: Request, dictCode: Int) async throws -> SysDictDataVO? {
        let query: SQLQueryString = """
            SELECT d.dict_data AS dictCode, d.dict_sort AS dictSort, d.dict_label AS dictLabel, d.dict_value AS dictValue,
                   d.css_class AS cssClass, d.list_class AS listClass, d.is_default AS isDefault, d.status,
                   t.dict_type AS dictType, d.create_by AS createBy, d.create_time AS createTime, d.remark
            FROM sys_dict_data d
            LEFT JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id
            WHERE d.dict_data = \(bind: dictCode) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysDictDataVO.self)
    }

    // ===== 新增/编辑字典数据（同类型下键值排重 + 回填 dict_type_dict_id） =====
    static func addOrUpdateData(_ req: Request, _ dto: ReqAddSysDictData, operatorName: String) async throws {
        let sql = req.sql
        if try await existsDictValue(sql, dictType: dto.dictType, dictValue: dto.dictValue, excludeCode: dto.dictCode) {
            throw apiError("该数据键值已存在，请更换")
        }
        guard let type = try await findTypeByType(sql, dictType: dto.dictType) else { throw apiError("字典类型不存在") }
        let now = utcNowString()
        if let dictCode = dto.dictCode {
            var update: SQLQueryString = "UPDATE sys_dict_data SET dict_sort = \(bind: dto.dictSort ?? 0), dict_label = \(bind: dto.dictLabel), dict_value = \(bind: dto.dictValue), css_class = \(bind: dto.cssClass), list_class = \(bind: dto.listClass), is_default = \(bind: dto.isDefault ?? "N"), status = \(bind: dto.status ?? "0"), dict_type_dict_id = \(bind: type.dictId), update_by = \(bind: operatorName), update_time = \(bind: now)"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE dict_data = \(bind: dictCode)"
            _ = try await sql.raw(update).all()
        } else {
            let insert: SQLQueryString = """
                INSERT INTO sys_dict_data (dict_sort, dict_label, dict_value, css_class, list_class, is_default, status,
                       dict_type_dict_id, create_by, update_by, create_time, update_time, remark)
                VALUES (\(bind: dto.dictSort ?? 0), \(bind: dto.dictLabel), \(bind: dto.dictValue), \(bind: dto.cssClass),
                        \(bind: dto.listClass), \(bind: dto.isDefault ?? "N"), \(bind: dto.status ?? "0"),
                        \(bind: type.dictId), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
                """
            _ = try await sql.raw(insert).all()
        }
    }

    static func deleteData(_ req: Request, dictCodes: [Int]) async throws {
        if dictCodes.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sys_dict_data WHERE dict_data IN ("
        del += SqlUtil.inList(dictCodes)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ===== 清除缓存（SCAN match dictPattern 批量删） =====
    static func refreshCache(_ req: Request) async throws {
        try await ScanUtil.deleteByPattern(req.application.redis, match: RedisKeys.dictPattern)
    }

    // ===== 私有辅助 =====

    private static func existsDictType(_ sql: SQLDatabase, dictType: String, excludeId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT dict_id AS dictId FROM sys_dict_type WHERE dict_type = \(bind: dictType)"
        if let excludeId { query += " AND dict_id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }

    private static func findTypeByType(_ sql: SQLDatabase, dictType: String) async throws -> SysDictTypeVO? {
        let query: SQLQueryString = "SELECT dict_id AS dictId, dict_name AS dictName, dict_type AS dictType, status FROM sys_dict_type WHERE dict_type = \(bind: dictType) LIMIT 1"
        return try await sql.raw(query).first(decoding: SysDictTypeVO.self)
    }

    private static func existsDictValue(_ sql: SQLDatabase, dictType: String, dictValue: String, excludeCode: Int?) async throws -> Bool {
        var query: SQLQueryString = """
            SELECT d.dict_data AS dictCode FROM sys_dict_data d
            INNER JOIN sys_dict_type t ON t.dict_id = d.dict_type_dict_id AND t.dict_type = \(bind: dictType)
            WHERE d.dict_value = \(bind: dictValue)
            """
        if let excludeCode { query += " AND d.dict_data <> \(bind: excludeCode)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }
}
