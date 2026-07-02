<?php

namespace app\modules\system\post;

use support\Db;
use support\Redis;
use app\common\RedisKeys;
use app\common\ApiException;
use app\modules\system\tenant\TenantClause;

// 岗位服务：静态方法 + query builder，关联在代码里拼，无 ORM 关系。逐行对齐 NestJS PostService
// 隔离表：读写经 TenantClause 加 tenant_id 过滤/落库（TENANT_ENABLE=false 时全部 no-op，seed 库无该列）
class PostService
{
    // list 查询返回的列（与 NestJS service select 完全一致，无 updateTime/updateBy/tenantId/version）
    private const LIST_COLS = ['post_id', 'post_code', 'post_name', 'create_time', 'post_sort', 'status', 'create_by', 'remark'];

    // 通过岗位编码查询（新增前查重）
    public static function findByPostCode(string $postCode): ?object
    {
        $q = Db::table('sys_post')->where('post_code', $postCode);
        TenantClause::apply($q);
        return $q->first();
    }

    // 新增或编辑：有 postId 走更新分支（先查存在性），无则插入
    public static function addOrUpdate(array $post): void
    {
        $now = gmdate('Y-m-d H:i:s');
        $postId = $post['postId'] ?? null;
        if ($postId) {
            $exist = self::findById((int) $postId);
            if (!$exist) {
                throw new ApiException('岗位不存在或不属于当前租户');
            }
            // 不允许客户端改 create_by/create_time，update_time 取服务端 UTC
            $q = Db::table('sys_post')->where('post_id', (int) $postId);
            TenantClause::apply($q);
            $q->update([
                'post_code' => $post['postCode'],
                'post_name' => $post['postName'],
                'post_sort' => $post['postSort'],
                'status' => $post['status'],
                'remark' => $post['remark'] ?? '',
                'update_by' => $post['updateBy'] ?? '',
                'update_time' => $now,
            ]);
            return;
        }
        // 插入：显式写 create_time/update_time = UTC now
        Db::table('sys_post')->insert(TenantClause::stamp([
            'post_code' => $post['postCode'],
            'post_name' => $post['postName'],
            'post_sort' => $post['postSort'],
            'status' => $post['status'],
            'remark' => $post['remark'] ?? '',
            'create_by' => $post['createBy'] ?? '',
            'update_by' => $post['updateBy'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]));
    }

    // 分页查询：findAndCount 双查（rows + count），take=0 时 LIMIT 0 返回空 rows 但 total 真实
    public static function list(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sys_post');
            TenantClause::apply($q);
            if (!empty($filter['postCode'])) {
                $q->where('post_code', 'like', '%' . $filter['postCode'] . '%');
            }
            if (!empty($filter['postName'])) {
                $q->where('post_name', 'like', '%' . $filter['postName'] . '%');
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };

        $total = (int) $build()->count();
        $rowsQuery = $build()->orderBy('post_sort', 'asc')->orderBy('create_time', 'asc');
        // take=0 复刻 TypeORM LIMIT 0：直接返回空，count 已取真实值
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $rowsQuery->offset($skip)->limit($take)->get(self::LIST_COLS)->all();
        return ['rows' => array_map([self::class, 'mapListRow'], $rows), 'total' => $total];
    }

    // 通过 id 查找（全列）；不存在返回 null（与 NestJS findById 一致，不抛错）
    public static function findById(int $postId): ?array
    {
        $q = Db::table('sys_post')->where('post_id', $postId);
        TenantClause::apply($q);
        $row = $q->first();
        return $row ? self::mapDetailRow($row) : null;
    }

    // 通过 id 数组删除（硬删除），ignore 影响行数，控制器恒返回 Ok
    public static function delete(array $postIds): void
    {
        $ids = array_values(array_filter(array_map('intval', $postIds), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        $q = Db::table('sys_post')->whereIn('post_id', $ids);
        TenantClause::apply($q);
        $q->delete();
    }

    // 导出岗位：复用 list 的 rows，status 走字典翻译，create_time 格式化 Y-m-d H:i:s（不转时区）
    // 返回 xlsx 二进制；列顺序/表头/翻译与 NestJS ExcelService 对齐
    public static function exportXlsx(array $filter, int $skip, int $take): string
    {
        $rows = self::list($filter, $skip, $take)['rows'];
        $dict = self::statusDictMap();

        $headers = ['岗位ID', '岗位编码', '岗位名称', '显示顺序', '状态', '创建时间', '创建人', '备注'];
        $spreadsheet = new \PhpOffice\PhpSpreadsheet\Spreadsheet();
        $sheet = $spreadsheet->getActiveSheet();
        $sheet->setTitle('表格1');
        $sheet->fromArray($headers, null, 'A1');
        $rowIndex = 2;
        foreach ($rows as $row) {
            $statusVal = (string) ($row['status'] ?? '');
            $sheet->fromArray([
                $row['postId'] ?? '',
                $row['postCode'] ?? '',
                $row['postName'] ?? '',
                $row['postSort'] ?? '',
                $dict[$statusVal] ?? '',
                self::formatExportTime($row['createTime'] ?? null),
                $row['createBy'] ?? '',
                $row['remark'] ?? '',
            ], null, 'A' . $rowIndex);
            $rowIndex++;
        }

        $writer = new \PhpOffice\PhpSpreadsheet\Writer\Xlsx($spreadsheet);
        ob_start();
        $writer->save('php://output');
        $binary = ob_get_clean();
        $spreadsheet->disconnectWorksheets();
        return $binary;
    }

    // 取 sys_normal_disable 字典 value->label 映射；先读共享缓存（NestJS 写入，camelCase），miss 则从 DB 重建并回写（无 TTL）
    private static function statusDictMap(): array
    {
        $key = RedisKeys::sysDict('sys_normal_disable');
        $cached = Redis::get($key);
        if ($cached !== null && $cached !== false) {
            $arr = json_decode($cached, true) ?: [];
        } else {
            $arr = self::rebuildStatusDict($key);
        }
        $map = [];
        foreach ($arr as $item) {
            // 兼容 camelCase（共享缓存）与 snake_case（本端重建）两种键名
            $value = $item['dictValue'] ?? $item['dict_value'] ?? null;
            $label = $item['dictLabel'] ?? $item['dict_label'] ?? '';
            if ($value !== null) {
                $map[(string) $value] = (string) $label;
            }
        }
        return $map;
    }

    // 从 DB 重建字典缓存：inner join dict_type(status=0,type=sys_normal_disable)，dict_data.status=0，order dict_sort
    private static function rebuildStatusDict(string $key): array
    {
        $rows = Db::table('sys_dict_data as dict_data')
            ->join('sys_dict_type as dict_type', 'dict_type.dict_id', '=', 'dict_data.dict_type_dict_id')
            ->where('dict_type.status', '0')
            ->where('dict_type.dict_type', 'sys_normal_disable')
            ->where('dict_data.status', '0')
            ->orderBy('dict_data.dict_sort')
            ->get(['dict_data.dict_value', 'dict_data.dict_label', 'dict_data.dict_sort'])
            ->all();
        // 回写共享缓存用 camelCase，与 NestJS 写入格式一致；无 TTL（对齐 dict.service 裸 set）
        $payload = array_map(fn ($r) => ['dictValue' => $r->dict_value, 'dictLabel' => $r->dict_label, 'dictSort' => $r->dict_sort], $rows);
        Redis::set($key, json_encode($payload, JSON_UNESCAPED_UNICODE));
        return $payload;
    }

    // list 行：snake_case -> camelCase，create_time 转 ISO-8601 UTC（.000Z）对齐 TypeORM Date.toJSON
    private static function mapListRow(object $row): array
    {
        return [
            'postId' => $row->post_id,
            'postCode' => $row->post_code,
            'postName' => $row->post_name,
            'createTime' => self::toIso($row->create_time),
            'postSort' => $row->post_sort,
            'status' => $row->status,
            'createBy' => $row->create_by,
            'remark' => $row->remark,
        ];
    }

    // by-id 行：全列 camelCase（不含 version，select:false），时间转 ISO-8601 UTC
    private static function mapDetailRow(object $row): array
    {
        return [
            'postId' => $row->post_id,
            'postCode' => $row->post_code,
            'postName' => $row->post_name,
            'postSort' => $row->post_sort,
            'status' => $row->status,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // DB datetime(6) -> ISO-8601 毫秒 + Z（与 ConfigService/DictService.toIso 完全一致，保持各模块输出统一）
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

    // 导出单元格时间：把 list 行的 ISO 字符串还原为 Y-m-d H:i:s（不转业务时区，对齐 NestJS moment formatExport）
    private static function formatExportTime(?string $iso): string
    {
        if (!$iso) {
            return '';
        }
        // list 行已是 ...THH:mm:ss.000Z，去掉 T 与毫秒 Z 即得 UTC 的 Y-m-d H:i:s
        $s = str_replace('T', ' ', $iso);
        return preg_replace('/\.\d+Z$/', '', $s);
    }
}
