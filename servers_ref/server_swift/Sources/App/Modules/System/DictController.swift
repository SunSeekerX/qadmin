import Vapor

// 字典控制器（system 下 dict/type 与 dict/data）。端点路径/权限串逐字对齐 NestJS sys_dict.controller.ts。
// dict/data/type/:dictType 仅登录可访问（前端 useDict 全站通用，不挂细粒度权限）。
// 固定子路径(list/refreshCache/optionselect/type)先于 :id 通配声明。
struct DictController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system")

        // 字典类型
        group.grouped(RequiresPermissions(["system:dict:add"]), RepeatSubmit()).post("dict", "type", use: addType)
        group.grouped(RequiresPermissions(["system:dict:query"])).get("dict", "type", "list", use: typeList)
        group.grouped(RequiresPermissions(["system:dict:remove"])).delete("dict", "type", "refreshCache", use: refreshCache)
        group.grouped(RequiresPermissions(["system:dict:query"])).get("dict", "type", "optionselect", use: optionSelect)
        group.grouped(RequiresPermissions(["system:dict:query"])).get("dict", "type", ":typeId", use: oneType)
        group.grouped(RequiresPermissions(["system:dict:remove"])).delete("dict", "type", ":typeIds", use: deleteType)
        group.grouped(RequiresPermissions(["system:dict:edit"]), RepeatSubmit()).put("dict", "type", use: updateType)

        // 字典数据
        group.get("dict", "data", "type", ":dictType", use: dataByDictType)  // 仅登录
        group.grouped(RequiresPermissions(["system:dict:query"])).get("dict", "data", "list", use: dataList)
        group.grouped(RequiresPermissions(["system:dict:add"]), RepeatSubmit()).post("dict", "data", use: addData)
        group.grouped(RequiresPermissions(["system:dict:query"])).get("dict", "data", ":dictCode", use: oneData)
        group.grouped(RequiresPermissions(["system:dict:edit"]), RepeatSubmit()).put("dict", "data", use: updateData)
        group.grouped(RequiresPermissions(["system:dict:remove"])).delete("dict", "data", ":dictDatas", use: deleteData)
    }

    // ===== 字典类型 =====

    func typeList(_ req: Request) async throws -> PageResponse<SysDictTypeVO> {
        let dto = try req.query.decode(ReqSysDictTypeList.self)
        let (rows, total) = try await DictMgmtService.typeList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func optionSelect(_ req: Request) async throws -> DataResponse<[SysDictTypeVO]> {
        DataResponse(try await DictMgmtService.typeOptionSelect(req))
    }

    func oneType(_ req: Request) async throws -> OptionalDataResponse<SysDictTypeVO> {
        guard let typeId = req.parameters.get("typeId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await DictMgmtService.findTypeById(req, dictId: typeId))
    }

    func addType(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysDictType.self)
        try req.assertMaxLen(dto.dictType, 100)
        try await DictMgmtService.addOrUpdateType(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateType(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysDictType.self)
        guard dto.dictId != nil else { throw apiError("参数错误") }
        try req.assertMaxLen(dto.dictType, 100)
        try await DictMgmtService.addOrUpdateType(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteType(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("typeIds") else { throw apiError("参数错误") }
        let dictIds = raw.split(separator: ",").compactMap { Int($0) }
        try await DictMgmtService.deleteTypes(req, dictIds: dictIds)
        return OkResponse()
    }

    func refreshCache(_ req: Request) async throws -> OkResponse {
        try await DictMgmtService.refreshCache(req)
        return OkResponse()
    }

    // ===== 字典数据 =====

    func dataByDictType(_ req: Request) async throws -> DataResponse<[SysDictDataVO]> {
        guard let dictType = req.parameters.get("dictType") else { throw apiError("参数错误") }
        return DataResponse(try await DictMgmtService.getDictDataByDictType(req, dictType: dictType))
    }

    func dataList(_ req: Request) async throws -> PageResponse<SysDictDataVO> {
        let dto = try req.query.decode(ReqSysDictDataList.self)
        let (rows, total) = try await DictMgmtService.dataList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func oneData(_ req: Request) async throws -> OptionalDataResponse<SysDictDataVO> {
        guard let dictCode = req.parameters.get("dictCode", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await DictMgmtService.findDataByCode(req, dictCode: dictCode))
    }

    func addData(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysDictData.self)
        try await DictMgmtService.addOrUpdateData(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateData(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysDictData.self)
        guard dto.dictCode != nil else { throw apiError("参数错误") }
        try await DictMgmtService.addOrUpdateData(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteData(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("dictDatas") else { throw apiError("参数错误") }
        let dictCodes = raw.split(separator: ",").compactMap { Int($0) }
        try await DictMgmtService.deleteData(req, dictCodes: dictCodes)
        return OkResponse()
    }
}
