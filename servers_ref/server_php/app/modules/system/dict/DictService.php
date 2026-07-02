<?php

namespace app\modules\system\dict;

use support\Db;
use support\Redis;
use app\common\Env;
use app\common\RedisKeys;
use app\common\ApiException;

// 字典服务（对齐 server/src/modules/system/dict/dict.service.ts）。无前缀表 dict_type / dict_data，无 ORM 关系，JOIN 手写
// FK 列名为混合大小写 dict_type_dict_id（init.sql 真实列名），所有引用加反引号
// 缓存逐字对齐 NestJS 物理 key qadmin:sys:dict:{dictType}（与 NestJS 共享运行态，TTL 86400）
class DictService
{
    // dict_type 列表/详情投影
    private const TYPE_COLS = ['dict_id', 'dict_name', 'dict_type', 'status', 'remark',
        'create_time', 'update_time', 'create_by', 'update_by'];

    // dict_data 投影（不含 dict_type_dict_id：NestJS 实体序列化不含 FK 列，缓存须字节对齐）
    private const DATA_COLS = ['dict_data', 'dict_sort', 'dict_label', 'dict_value', 'css_class', 'list_class',
        'is_default', 'status', 'remark', 'create_time', 'update_time', 'create_by', 'update_by'];

    // ========== 字典类型 ==========

    // 新增或编辑字典类型：同名查重（编辑排除自身），命中报错；否则 INSERT/UPDATE
    public static function addOrUpdateType(array $dto): void
    {
        $dictId = $dto['dictId'] ?? null;
        if (self::findByDictType($dto['dictType'], $dictId)) {
            throw new ApiException('该字典类型已存在，请更换');
        }
        $now = gmdate('Y-m-d H:i:s');
        if ($dictId) {
            Db::table('sys_dict_type')->where('dict_id', (int) $dictId)->update([
                'dict_name' => $dto['dictName'] ?? '',
                'dict_type' => $dto['dictType'] ?? '',
                'status' => $dto['status'] ?? '0',
                'remark' => $dto['remark'] ?? '',
                'update_by' => $dto['updateBy'] ?? '',
                'update_time' => $now,
            ]);
            return;
        }
        Db::table('sys_dict_type')->insert([
            'dict_name' => $dto['dictName'] ?? '',
            'dict_type' => $dto['dictType'] ?? '',
            'status' => $dto['status'] ?? '0',
            'remark' => $dto['remark'] ?? '',
            'create_by' => $dto['createBy'] ?? '',
            'update_by' => $dto['updateBy'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 分页查询字典类型：dictName/dictType 模糊、status 精确、params 时间范围（含 end+1天），order create_time ASC
    public static function typeList(array $dto, int $offset, int $limit): array
    {
        $q = Db::table('sys_dict_type');
        if (!empty($dto['dictName'])) {
            $q->where('dict_name', 'like', '%' . $dto['dictName'] . '%');
        }
        if (!empty($dto['dictType'])) {
            $q->where('dict_type', 'like', '%' . $dto['dictType'] . '%');
        }
        if (!empty($dto['status'])) {
            $q->where('status', $dto['status']);
        }
        if (!empty($dto['params']) && is_array($dto['params'])) {
            // 业务时区日期范围 → UTC（对齐 NestJS bizDateRangeWhere）
            [$lo, $hi] = Env::bizDateRange($dto['params']['beginTime'] ?? null, $dto['params']['endTime'] ?? null);
            if ($lo) $q->where('create_time', '>=', $lo);
            if ($hi) $q->where('create_time', '<=', $hi);
        }
        $q->orderBy('create_time', 'asc');
        $total = (clone $q)->count();
        // NestJS take=0/缺省 => 不加 LIMIT（返回全部）
        $rows = $limit > 0 ? $q->offset($offset)->limit($limit)->get(self::TYPE_COLS) : $q->get(self::TYPE_COLS);
        return ['rows' => array_map([self::class, 'typeToJson'], $rows->all()), 'total' => (int) $total];
    }

    // 按 dictType 查重，dictId 存在则排除自身
    public static function findByDictType(string $dictType, $dictId = null): ?object
    {
        $q = Db::table('sys_dict_type')->where('dict_type', $dictType);
        if ($dictId) {
            $q->where('dict_id', '!=', (int) $dictId);
        }
        return $q->first();
    }

    // 通过 id 数组删除类型：有子数据的类型先报错（NestJS 用 dictId + 顿号），否则 DELETE WHERE dict_id IN
    public static function deleteByDictIdArr(array $dictIdArr): void
    {
        $ids = array_values(array_filter(array_map('intval', $dictIdArr), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        // 一次聚合查出每个类型的子数据，过滤出有子数据的 dictId（混合大小写列名由 builder 自动加引号）
        $errorIds = Db::table('sys_dict_data')
            ->whereIn('dict_type_dict_id', $ids)
            ->groupBy('dict_type_dict_id')
            ->pluck('dict_type_dict_id')
            ->all();
        if ($errorIds) {
            $idStr = implode('、', array_map('strval', $errorIds));
            throw new ApiException("字典编号为{$idStr}的字典存在字典值，请先删除字典值");
        }
        Db::table('sys_dict_type')->whereIn('dict_id', $ids)->delete();
    }

    // 通过 id 查找字典类型（未找到返回 null）
    public static function findDictTypeById(int $dictId): ?array
    {
        $row = Db::table('sys_dict_type')->where('dict_id', $dictId)->first(self::TYPE_COLS);
        return $row ? self::typeToJson($row) : null;
    }

    // ========== 字典数据 ==========

    // 通过 dictType 取字典数据（排除停用，缓存 read-then-rebuild）：缓存命中直接返回，否则查 DB 写缓存（无 TTL）
    public static function getDictDataByDictType(string $dictType): array
    {
        $cached = Redis::get(RedisKeys::sysDict($dictType));
        if ($cached !== null && $cached !== false) {
            return json_decode($cached, true) ?: [];
        }
        $rows = Db::table('sys_dict_data as dictData')
            ->join('sys_dict_type as dictType', function ($join) use ($dictType) {
                $join->on('dictType.dict_id', '=', 'dictData.dict_type_dict_id')
                    ->where('dictType.status', '=', '0')
                    ->where('dictType.dict_type', '=', $dictType);
            })
            ->where('dictData.status', '0')
            ->orderBy('dictData.dict_sort', 'asc')
            ->get(self::prefixedDataCols('dictData'));
        $list = array_map([self::class, 'dataToJson'], $rows->all());
        // 字典缓存写 TTL（对齐 NestJS sys:dict TTL 86400），避免无 TTL 永不过期残留旧值
        Redis::setex(RedisKeys::sysDict($dictType), RedisKeys::TTL_DICT_CACHE, json_encode($list, JSON_UNESCAPED_UNICODE));
        return $list;
    }

    // 清除字典缓存：SCAN match qadmin:sys:dict:* 后 DEL（禁用 KEYS）
    public static function refreshCache(): void
    {
        $cursor = '0';
        $keys = [];
        do {
            [$cursor, $batch] = Redis::scan($cursor, ['MATCH' => 'qadmin:sys:dict:*', 'COUNT' => 100]);
            if ($batch) {
                $keys = array_merge($keys, $batch);
            }
        } while ((string) $cursor !== '0');
        if ($keys) {
            Redis::del(...$keys);
        }
    }

    // 分页查询字典数据：INNER JOIN 仅按 dict_type 字符串匹配（不限类型/数据停用），status 精确、dictLabel 模糊
    public static function dictDataList(array $dto, int $offset, int $limit): array
    {
        $q = Db::table('sys_dict_data as dictData')
            ->join('sys_dict_type as dictType', function ($join) use ($dto) {
                $join->on('dictType.dict_id', '=', 'dictData.dict_type_dict_id')
                    ->where('dictType.dict_type', '=', $dto['dictType']);
            });
        if (!empty($dto['status'])) {
            $q->where('dictData.status', $dto['status']);
        }
        if (!empty($dto['dictLabel'])) {
            $q->where('dictData.dict_label', 'like', '%' . $dto['dictLabel'] . '%');
        }
        $q->orderBy('dictData.dict_sort', 'asc')->orderBy('dictData.create_time', 'asc');
        $total = (clone $q)->count();
        $rows = $limit > 0
            ? $q->offset($offset)->limit($limit)->get(self::prefixedDataCols('dictData'))
            : $q->get(self::prefixedDataCols('dictData'));
        return ['rows' => array_map([self::class, 'dataToJson'], $rows->all()), 'total' => (int) $total];
    }

    // 新增或编辑字典数据：键值查重（编辑排除自身）-> 解析类型 FK -> INSERT/UPDATE
    public static function addOrUpdateDictData(array $dto): void
    {
        $dictCode = $dto['dictCode'] ?? null;
        if (self::getDictDataByTypeOrValue($dto['dictType'], $dto['dictValue'], $dictCode)) {
            throw new ApiException('该数据键值已存在，请更换');
        }
        // 解析类型实体设 FK，类型不存在则抛错（对齐 NestJS throw '字典类型不存在'）
        $type = self::findByDictType($dto['dictType']);
        if (!$type) {
            throw new ApiException('字典类型不存在');
        }
        $fk = (int) $type->dict_id;
        $now = gmdate('Y-m-d H:i:s');
        if ($dictCode) {
            Db::table('sys_dict_data')->where('dict_data', (int) $dictCode)->update([
                'dict_sort' => (int) ($dto['dictSort'] ?? 0),
                'dict_label' => $dto['dictLabel'] ?? '',
                'dict_value' => $dto['dictValue'] ?? '',
                'css_class' => $dto['cssClass'] ?? null,
                'list_class' => $dto['listClass'] ?? null,
                'is_default' => $dto['isDefault'] ?? 'N',
                'status' => $dto['status'] ?? '0',
                'remark' => $dto['remark'] ?? '',
                'dict_type_dict_id' => $fk,
                'update_by' => $dto['updateBy'] ?? '',
                'update_time' => $now,
            ]);
            return;
        }
        Db::table('sys_dict_data')->insert([
            'dict_sort' => (int) ($dto['dictSort'] ?? 0),
            'dict_label' => $dto['dictLabel'] ?? '',
            'dict_value' => $dto['dictValue'] ?? '',
            'css_class' => $dto['cssClass'] ?? null,
            'list_class' => $dto['listClass'] ?? null,
            'is_default' => $dto['isDefault'] ?? 'N',
            'status' => $dto['status'] ?? '0',
            'remark' => $dto['remark'] ?? '',
            'dict_type_dict_id' => $fk,
            'create_by' => $dto['createBy'] ?? '',
            'update_by' => $dto['updateBy'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 通过 dictCode 取字典数据（含类型字符串）：未找到返回 null（PHP 不复刻 NestJS 的 NPE/500，返回 data:null 更安全）
    public static function findDictDataById(int $dictCode): ?array
    {
        $row = Db::table('sys_dict_data as d')
            ->leftJoin('sys_dict_type as t', 't.dict_id', '=', 'd.dict_type_dict_id')
            ->where('d.dict_data', $dictCode)
            ->first(array_merge(self::prefixedDataCols('d'), ['t.dict_type as dictTypeStr']));
        if (!$row) {
            return null;
        }
        $json = self::dataToJson($row);
        $json['dictType'] = $row->dictTypeStr;
        return $json;
    }

    // 删除字典数据：DELETE WHERE dict_data IN（无存在性/关联校验）
    public static function deleteDictDataByids(array $dictCodes): void
    {
        $ids = array_values(array_filter(array_map('intval', $dictCodes), fn ($v) => $v > 0));
        if ($ids) {
            Db::table('sys_dict_data')->whereIn('dict_data', $ids)->delete();
        }
    }

    // 通过类型 + 键值查重：编辑时排除自身 dictCode；命中返回行，否则 null
    public static function getDictDataByTypeOrValue(string $dictType, string $dictValue, $dictCode = null): ?object
    {
        $q = Db::table('sys_dict_data as dictData')
            ->join('sys_dict_type as dictType', function ($join) use ($dictType) {
                $join->on('dictType.dict_id', '=', 'dictData.dict_type_dict_id')
                    ->where('dictType.dict_type', '=', $dictType);
            })
            ->where('dictData.dict_value', $dictValue);
        if ($dictCode) {
            $q->where('dictData.dict_data', '!=', (int) $dictCode);
        }
        return $q->first(['dictData.dict_data']);
    }

    // ========== 序列化 ==========

    // DATA_COLS 加表别名前缀，供 JOIN 投影
    private static function prefixedDataCols(string $alias): array
    {
        return array_map(fn ($c) => "$alias.$c", self::DATA_COLS);
    }

    // dict_type 行 -> JSON：列名转 camelCase，时间转 ISO-8601 UTC
    private static function typeToJson(object $row): array
    {
        return [
            'dictId' => $row->dict_id,
            'dictName' => $row->dict_name,
            'dictType' => $row->dict_type,
            'status' => $row->status,
            'remark' => $row->remark,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
        ];
    }

    // dict_data 行 -> JSON：列名转 camelCase，时间转 ISO-8601 UTC（不含 dict_type_dict_id）
    private static function dataToJson(object $row): array
    {
        return [
            'dictCode' => $row->dict_data,
            'dictSort' => $row->dict_sort,
            'dictLabel' => $row->dict_label,
            'dictValue' => $row->dict_value,
            'cssClass' => $row->css_class,
            'listClass' => $row->list_class,
            'isDefault' => $row->is_default,
            'status' => $row->status,
            'remark' => $row->remark,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
        ];
    }

    // MySQL datetime(6)（UTC）-> ISO-8601 UTC：2022-01-06T05:39:57.695Z
    private static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }
}
