<?php

namespace app\modules\system\sensitive_word;

use support\Db;
use app\common\ApiException;

// 敏感词服务：静态方法 + query builder，无 ORM 关系。逐行对齐 NestJS SensitiveWordService
// 维护进程内 DFA(trie)：从启用词(status='0')构建，本 worker 写后即重建；多 worker/多端靠各自写或重启自愈（与 NestJS 注释一致，无 Pub/Sub）
class SensitiveWordService
{
    // L1 进程内 DFA root：['children'=>[char=>node], 'end'=>bool]。null 表示尚未构建（首次访问时懒构建，等价 onModuleInit().reload()）
    private static ?array $trie = null;

    // 详情/列表返回列（version 排除，对齐 @VersionColumn select:false）
    private const DETAIL_COLS = ['id', 'word', 'status', 'create_time', 'update_time', 'create_by', 'update_by', 'remark'];

    // ========== 纯函数：DFA trie 构建与匹配（不碰 DB/Redis，按 UTF-8 码点迭代以对齐 JS for...of 语义）==========

    // 构建 trie，空词跳过；按码点切分（mb_str_split），与 JS 字符串迭代一致
    public static function buildTrie(array $words): array
    {
        $root = ['children' => [], 'end' => false];
        foreach ($words as $word) {
            if ($word === null || $word === '') {
                continue;
            }
            $node = &$root;
            foreach (mb_str_split((string) $word, 1, 'UTF-8') as $char) {
                if (!isset($node['children'][$char])) {
                    $node['children'][$char] = ['children' => [], 'end' => false];
                }
                $node = &$node['children'][$char];
            }
            $node['end'] = true;
            unset($node);
        }
        return $root;
    }

    // 返回文本命中的敏感词（去重，首次发现顺序），不在首个 end 处 break 以兼顾长词
    public static function matchAll(array $root, string $text): array
    {
        $chars = mb_str_split($text, 1, 'UTF-8');
        $len = count($chars);
        $found = [];
        for ($i = 0; $i < $len; $i++) {
            $node = $root;
            $j = $i;
            while ($j < $len && isset($node['children'][$chars[$j]])) {
                $node = $node['children'][$chars[$j]];
                $j++;
                if ($node['end']) {
                    $word = implode('', array_slice($chars, $i, $j - $i));
                    $found[$word] = true;
                }
            }
        }
        return array_keys($found);
    }

    // 将命中的敏感词替换为掩码字符；每个起点取最长匹配 [i,lastEnd) 掩码，i+1 继续，重叠匹配全覆盖
    public static function replaceAll(array $root, string $text, string $maskChar): string
    {
        $chars = mb_str_split($text, 1, 'UTF-8');
        $len = count($chars);
        for ($i = 0; $i < $len; $i++) {
            $node = $root;
            $j = $i;
            $lastEnd = -1;
            while ($j < $len && isset($node['children'][$chars[$j]])) {
                $node = $node['children'][$chars[$j]];
                $j++;
                if ($node['end']) {
                    $lastEnd = $j;
                }
            }
            for ($k = $i; $k < $lastEnd; $k++) {
                $chars[$k] = $maskChar;
            }
        }
        return implode('', $chars);
    }

    // ========== trie 生命周期 ==========

    // 从 DB 重建内存 DFA（仅启用词），每次写后调用
    public static function reload(): void
    {
        $rows = Db::table('sensitive_word')->where('status', '0')->get(['word'])->all();
        self::$trie = self::buildTrie(array_map(fn ($r) => $r->word, $rows));
    }

    // 取 trie，首次访问时懒构建（等价 NestJS onModuleInit().reload()）
    private static function trie(): array
    {
        if (self::$trie === null) {
            self::reload();
        }
        return self::$trie;
    }

    // ========== 对外检测接口（供本模块 test 及其他业务模块调用）==========

    // 返回文本命中的敏感词列表；falsy 文本短路返回 []
    public static function validate(?string $text): array
    {
        if ($text === null || $text === '') {
            return [];
        }
        return self::matchAll(self::trie(), $text);
    }

    // 文本是否合规（无敏感词）
    public static function isValid(?string $text): bool
    {
        return count(self::validate($text)) === 0;
    }

    // 将敏感词替换为掩码；falsy 文本原样返回
    public static function replace(?string $text, string $maskChar = '*'): string
    {
        if ($text === null || $text === '') {
            return (string) $text;
        }
        return self::replaceAll(self::trie(), $text, $maskChar);
    }

    // ========== CRUD ==========

    // 新增：create_by/update_by 不写操作者（对齐 NestJS，保持 DB 默认 ''），create_time=update_time=UTC now，后重建 trie
    public static function add(array $dto): void
    {
        $now = gmdate('Y-m-d H:i:s');
        Db::table('sensitive_word')->insert([
            'word' => $dto['word'],
            'status' => $dto['status'] ?? '0',
            'remark' => $dto['remark'] ?? '',
            'create_by' => '',
            'update_by' => '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
        self::reload();
    }

    // 编辑：存在性校验后仅更新 word/status/update_time（remark/create_* 保留），后重建 trie
    public static function update(array $dto): void
    {
        $exist = Db::table('sensitive_word')->where('id', $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('敏感词不存在');
        }
        Db::table('sensitive_word')->where('id', $dto['id'])->update([
            'word' => $dto['word'],
            'status' => $dto['status'] ?? '0',
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        self::reload();
    }

    // 删除：WHERE id IN 单条 SQL 硬删除，后重建 trie
    public static function delete(array $idArr): void
    {
        $ids = array_values(array_filter(array_map('intval', $idArr), fn ($v) => $v > 0));
        if ($ids) {
            Db::table('sensitive_word')->whereIn('id', $ids)->delete();
        }
        self::reload();
    }

    // 分页：findAndCount 双查，ORDER BY create_time ASC（硬编码，忽略 orderByColumn/isAsc），take=0 复刻 TypeORM LIMIT 0 无限制语义
    public static function list(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sensitive_word');
            // word 模糊：仅 '' 跳过（对齐 NestJS if(dto.word)，空串 falsy）
            if (isset($filter['word']) && $filter['word'] !== '') {
                $q->where('word', 'like', '%' . $filter['word'] . '%');
            }
            // status 精确：'0' 是合法值（JS '0' truthy 不跳过），仅 null/'' 不过滤
            if (isset($filter['status']) && $filter['status'] !== '') {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        $rowsQuery = $build()->orderBy('create_time', 'asc');
        // take<=0：复刻 TypeORM take:0 即无 LIMIT，返回全部行（total 同口径）
        if ($take > 0) {
            $rowsQuery->offset($skip)->limit($take);
        }
        $rows = $rowsQuery->get(self::DETAIL_COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // 通过 id 查找（全列，version 除外）；不存在返回 null（对齐 findOneBy，不抛错）
    public static function findById(int $id): ?array
    {
        $row = Db::table('sensitive_word')->where('id', $id)->first(self::DETAIL_COLS);
        return $row ? self::mapRow($row) : null;
    }

    // 行：snake_case -> camelCase，时间转 ISO-8601 UTC（.000Z，对齐其他模块 TypeORM Date.toJSON 输出）
    private static function mapRow(object $row): array
    {
        return [
            'id' => $row->id,
            'word' => $row->word,
            'status' => $row->status,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // DB datetime -> ISO-8601 毫秒 + Z（与 PostService/ConfigService.toIso 一致）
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
