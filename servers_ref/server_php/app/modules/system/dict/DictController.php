<?php

namespace app\modules\system\dict;

use support\Response;
use support\Redis;
use app\common\Request;
use app\common\Result;
use app\common\Pagination;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\OperLog;

// 字典管理控制器（薄壳）。对齐 server/src/modules/system/dict/dict.controller.ts
// 权限位严格跟 NestJS：type 系列 + data 系列 + refreshCache 均有权限位；仅 data/type/:dictType 字典渲染端点仅登录
class DictController
{
    // ========== 字典类型 ==========

    // 新增字典类型
    #[RepeatSubmit]
    #[RequiresPermissions('system:dict:add')]
    #[OperLog(title: '字典类型', businessType: BusinessType::INSERT)]
    public function addType(Request $request): Response
    {
        $dto = self::typeBody($request);
        if (!is_string($dto['dictName']) || $dto['dictName'] === '') {
            throw new ApiException('dictName must be a string', 400);
        }
        if (!is_string($dto['dictType']) || $dto['dictType'] === '') {
            throw new ApiException('dictType must be a string', 400);
        }
        $userName = self::userName($request->userId);
        $dto['createBy'] = $dto['updateBy'] = $userName;
        unset($dto['dictId']);
        DictService::addOrUpdateType($dto);
        return Result::ok();
    }

    // 分页查询字典类型列表
    #[RequiresPermissions('system:dict:query')]
    public function typeList(Request $request): Response
    {
        [$offset, $limit] = self::paging($request);
        $result = DictService::typeList(self::typeQueryFilter($request), $offset, $limit);
        return Result::page($result['rows'], $result['total']);
    }

    // 刷新缓存（对齐 NestJS，挂 dict:remove）
    #[RequiresPermissions('system:dict:remove')]
    public function refreshCache(Request $request): Response
    {
        DictService::refreshCache();
        return Result::ok();
    }

    // 类型下拉（全量，无过滤无分页）；DataObj.create(rows) -> data:[...]
    #[RequiresPermissions('system:dict:query')]
    public function optionselect(Request $request): Response
    {
        $result = DictService::typeList([], 0, 0);
        return Result::data($result['rows']);
    }

    // 通过 id 查询字典类型（未找到 data:null）
    #[RequiresPermissions('system:dict:query')]
    public function oneType(Request $request, $typeId): Response
    {
        return Result::data(DictService::findDictTypeById((int) $typeId));
    }

    // 删除字典类型（逗号分隔 id，含子数据则拒绝）
    #[RequiresPermissions('system:dict:remove')]
    #[OperLog(title: '字典类型', businessType: BusinessType::DELETE)]
    public function deleteType(Request $request, $typeIds): Response
    {
        DictService::deleteByDictIdArr(self::splitIds($typeIds));
        return Result::ok();
    }

    // 编辑字典类型
    #[RepeatSubmit]
    #[RequiresPermissions('system:dict:edit')]
    #[OperLog(title: '字典类型', businessType: BusinessType::UPDATE)]
    public function updateType(Request $request): Response
    {
        $dto = self::typeBody($request);
        $dto['dictId'] = $request->post('dictId');
        $dto['updateBy'] = self::userName($request->userId);
        DictService::addOrUpdateType($dto);
        return Result::ok();
    }

    // 导出字典类型（与 list 同过滤，从 body 取；@Keep -> 原始 xlsx 流）
    #[RepeatSubmit]
    #[RequiresPermissions('system:dict:export')]
    #[OperLog(title: '字典类型', businessType: BusinessType::EXPORT)]
    public function exportType(Request $request): Response
    {
        [$offset, $limit] = self::pagingBody($request);
        $result = DictService::typeList(self::typeBodyFilter($request), $offset, $limit);
        return DictExcel::exportType($result['rows']);
    }

    // ========== 字典数据 ==========

    // 通过字典类型查询字典数据（走缓存）；字典渲染全站通用，保持仅登录可访问，DataObj.create(rows) -> data:[...]
    public function dataByDictType(Request $request, $dictType): Response
    {
        return Result::data(DictService::getDictDataByDictType((string) $dictType));
    }

    // 分页查询字典数据列表（dictType 必填）
    #[RequiresPermissions('system:dict:query')]
    public function dataList(Request $request): Response
    {
        $dictType = $request->get('dictType');
        if (!is_string($dictType) || $dictType === '') {
            throw new ApiException('dictType must be a string', 400);
        }
        [$offset, $limit] = self::paging($request);
        $filter = [
            'dictType' => $dictType,
            'dictLabel' => $request->get('dictLabel'),
            'status' => $request->get('status'),
        ];
        $result = DictService::dictDataList($filter, $offset, $limit);
        return Result::page($result['rows'], $result['total']);
    }

    // 新增字典数据。controller + service 双查重，行为等价
    #[RepeatSubmit]
    #[RequiresPermissions('system:dict:add')]
    public function addData(Request $request): Response
    {
        $dto = self::dataBody($request);
        if (!is_string($dto['dictType']) || $dto['dictType'] === '') {
            throw new ApiException('dictType must be a string', 400);
        }
        if (DictService::getDictDataByTypeOrValue($dto['dictType'], $dto['dictValue'])) {
            throw new ApiException('该数据键值已存在，请更换');
        }
        $userName = self::userName($request->userId);
        $dto['createBy'] = $dto['updateBy'] = $userName;
        unset($dto['dictCode']);
        DictService::addOrUpdateDictData($dto);
        return Result::ok();
    }

    // 通过 dictCode 查询字典数据（含类型字符串；未找到 data:null）
    #[RequiresPermissions('system:dict:query')]
    public function oneData(Request $request, $dictCode): Response
    {
        return Result::data(DictService::findDictDataById((int) $dictCode));
    }

    // 编辑字典数据
    #[RepeatSubmit]
    #[RequiresPermissions('system:dict:edit')]
    public function updateData(Request $request): Response
    {
        $dto = self::dataBody($request);
        $dto['dictCode'] = $request->post('dictCode');
        $dto['updateBy'] = self::userName($request->userId);
        DictService::addOrUpdateDictData($dto);
        return Result::ok();
    }

    // 删除字典数据（逗号分隔 id）
    #[RequiresPermissions('system:dict:remove')]
    public function deleteData(Request $request, $dictDatas): Response
    {
        DictService::deleteDictDataByids(self::splitIds($dictDatas));
        return Result::ok();
    }

    // 导出字典数据（从 body 取过滤；@Keep -> 原始 xlsx 流）
    #[RepeatSubmit]
    #[RequiresPermissions('system:dict:export')]
    public function exportData(Request $request): Response
    {
        $dictType = (string) ($request->post('dictType') ?? '');
        [$offset, $limit] = self::pagingBody($request);
        $filter = [
            'dictType' => $dictType,
            'dictLabel' => $request->post('dictLabel'),
            'status' => $request->post('status'),
        ];
        $result = DictService::dictDataList($filter, $offset, $limit);
        return DictExcel::exportData($result['rows']);
    }

    // ========== 私有 ==========

    // 从 Redis 取操作人名（对齐 NestJS UserInfoPipe，admin:userName:token:{uid}）
    private static function userName($userId): string
    {
        return (string) (Redis::get(RedisKeys::adminName($userId)) ?? '');
    }

    // 分页（query）：pageNum/pageSize 都未传时 limit=0（不限制，对齐 NestJS take=0）
    private static function paging(Request $request): array
    {
        $hasPaging = $request->get('pageNum') !== null && $request->get('pageSize') !== null;
        if (!$hasPaging) {
            return [0, 0];
        }
        $p = Pagination::of($request);
        return [$p->offset, $p->pageSize];
    }

    // 分页（body）：导出从 body 取，缺省 limit=0（不限制，导出全部）
    private static function pagingBody(Request $request): array
    {
        $pageNum = (int) ($request->post('pageNum') ?: 1);
        $pageSize = (int) ($request->post('pageSize') ?: 0);
        $offset = ($pageNum - 1) * max(0, $pageSize);
        return [$offset, $pageSize];
    }

    // 逗号分隔 id 字符串 -> 非空数组
    private static function splitIds($raw): array
    {
        return array_values(array_filter(array_map('trim', explode(',', (string) $raw)), fn ($v) => $v !== ''));
    }

    // 类型新增/编辑 body 白名单
    private static function typeBody(Request $request): array
    {
        // 字段最大长度，对齐 NestJS @MaxLength(100)
        if (mb_strlen((string) ($request->post('dictType') ?? '')) > 100) {
            throw new ApiException('dictType 长度不能超过 100', 400);
        }
        return [
            'dictName' => $request->post('dictName') ?? '',
            'dictType' => $request->post('dictType') ?? '',
            'status' => (string) ($request->post('status') ?? '0'),
            'remark' => (string) ($request->post('remark') ?? ''),
        ];
    }

    // 类型列表过滤（query），含 params[beginTime]/params[endTime] 嵌套
    private static function typeQueryFilter(Request $request): array
    {
        return [
            'dictName' => $request->get('dictName'),
            'dictType' => $request->get('dictType'),
            'status' => $request->get('status'),
            'params' => $request->get('params'),
        ];
    }

    // 类型导出过滤（body）
    private static function typeBodyFilter(Request $request): array
    {
        return [
            'dictName' => $request->post('dictName'),
            'dictType' => $request->post('dictType'),
            'status' => $request->post('status'),
            'params' => $request->post('params'),
        ];
    }

    // 数据新增/编辑 body 白名单（createBy/updateBy/dictCode 由 controller 覆盖）
    private static function dataBody(Request $request): array
    {
        return [
            'dictSort' => (int) ($request->post('dictSort') ?? 0),
            'dictLabel' => (string) ($request->post('dictLabel') ?? ''),
            'dictValue' => (string) ($request->post('dictValue') ?? ''),
            'cssClass' => $request->post('cssClass'),
            'listClass' => $request->post('listClass'),
            'isDefault' => (string) ($request->post('isDefault') ?? 'N'),
            'status' => (string) ($request->post('status') ?? '0'),
            'remark' => (string) ($request->post('remark') ?? ''),
            'dictType' => $request->post('dictType') ?? '',
        ];
    }
}
