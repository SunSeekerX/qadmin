<?php

namespace app\biz\nav;

use support\Db;
use app\common\ApiException;

// 导航服务：静态方法 + query builder，分类↔网站分组在代码里做（无 JOIN/FK），逐行对齐 NestJS NavService
// 表 biz_nav_category / biz_nav_website 无 tenant_id —— 全局共享，永不叠加租户过滤
class NavService
{
    // SELECT 列：与读响应字段完全一致
    private const CATEGORY_COLS = ['create_time', 'update_time', 'create_by', 'update_by', 'remark', 'id', 'name', 'sort'];
    private const WEBSITE_COLS = ['create_time', 'update_time', 'create_by', 'update_by', 'remark', 'id', 'name', 'description', 'url', 'color', 'sort', 'categoryId'];

    // ========== 分类 ==========

    // 全部分类（/data 用，仅 sort ASC，无 createTime 次序）
    public static function getCategories(): array
    {
        $rows = Db::table('biz_nav_category')->orderBy('sort', 'asc')->orderBy('id', 'asc')->get(self::CATEGORY_COLS)->all();
        return array_map([self::class, 'mapCategory'], $rows);
    }

    // 分页分类：order sort ASC, create_time ASC；take=0 -> 不加 LIMIT 返回全部（复刻 PaginationPipe take 缺省语义）
    public static function getCategoriesPaging(int $skip, int $take): array
    {
        $total = (int) Db::table('biz_nav_category')->count();
        $q = Db::table('biz_nav_category')->orderBy('sort', 'asc')->orderBy('create_time', 'asc');
        if ($take > 0) {
            $q->offset(max(0, $skip))->limit($take);
        }
        $rows = $q->get(self::CATEGORY_COLS)->all();
        return ['rows' => array_map([self::class, 'mapCategory'], $rows), 'total' => $total];
    }

    // 分类详情；不存在抛 404
    public static function getCategoryById(int $id): array
    {
        $row = Db::table('biz_nav_category')->where('id', $id)->first(self::CATEGORY_COLS);
        if (!$row) {
            throw new ApiException("分类ID {$id} 不存在", 404);
        }
        return self::mapCategory($row);
    }

    // 创建分类：sort = dto.sort || 0，create_by/update_by='' ，时间 UTC now；返回插入行
    public static function createCategory(array $dto): array
    {
        $now = gmdate('Y-m-d H:i:s');
        $sort = self::sortOrZero($dto['sort'] ?? null);
        $id = Db::table('biz_nav_category')->insertGetId([
            'name' => $dto['name'],
            'sort' => $sort,
            'create_time' => $now,
            'update_time' => $now,
            'create_by' => '',
            'update_by' => '',
            'remark' => $dto['remark'] ?? '',
        ]);
        // 对齐 NestJS save() 返回内存实体：时间为本次写入的 UTC now
        return [
            'createTime' => self::toIso($now),
            'updateTime' => self::toIso($now),
            'createBy' => '',
            'updateBy' => '',
            'remark' => $dto['remark'] ?? '',
            'id' => (int) $id,
            'name' => $dto['name'],
            'sort' => $sort,
        ];
    }

    // 更新分类：先查（404）-> 合并 body -> UPDATE set 提供列 + update_time=now -> 返回合并行
    public static function updateCategory(int $id, array $dto): array
    {
        $row = Db::table('biz_nav_category')->where('id', $id)->first();
        if (!$row) {
            throw new ApiException("分类ID {$id} 不存在", 404);
        }
        $now = gmdate('Y-m-d H:i:s');
        $update = ['update_time' => $now];
        if (array_key_exists('name', $dto)) {
            $update['name'] = $dto['name'];
        }
        if (array_key_exists('sort', $dto)) {
            $update['sort'] = $dto['sort'];
        }
        if (array_key_exists('remark', $dto)) {
            $update['remark'] = $dto['remark'];
        }
        Db::table('biz_nav_category')->where('id', $id)->update($update);

        return [
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($now),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => array_key_exists('remark', $dto) ? $dto['remark'] : $row->remark,
            'id' => (int) $row->id,
            'name' => array_key_exists('name', $dto) ? $dto['name'] : $row->name,
            'sort' => array_key_exists('sort', $dto) ? $dto['sort'] : (int) $row->sort,
        ];
    }

    // 删除分类（级联）：先查 404 -> 删子网站 -> 删分类；affected=0 再抛 404
    public static function deleteCategory(int $id): void
    {
        self::getCategoryById($id);
        Db::table('biz_nav_website')->where('categoryId', $id)->delete();
        $affected = Db::table('biz_nav_category')->where('id', $id)->delete();
        if ($affected === 0) {
            throw new ApiException("分类ID {$id} 不存在", 404);
        }
    }

    // 批量删分类（级联）：无存在性校验，空数组不删；各一条 SQL
    public static function deleteCategoryByIds(array $ids): void
    {
        if (!$ids) {
            return;
        }
        Db::table('biz_nav_website')->whereIn('categoryId', $ids)->delete();
        Db::table('biz_nav_category')->whereIn('id', $ids)->delete();
    }

    // ========== 网站 ==========

    // 全部网站（/data /websites 用，仅 sort ASC）
    public static function getWebsites(): array
    {
        $rows = Db::table('biz_nav_website')->orderBy('sort', 'asc')->orderBy('id', 'asc')->get(self::WEBSITE_COLS)->all();
        return array_map([self::class, 'mapWebsite'], $rows);
    }

    // 网站详情；不存在抛 404
    public static function getWebsiteById(int $id): array
    {
        $row = Db::table('biz_nav_website')->where('id', $id)->first(self::WEBSITE_COLS);
        if (!$row) {
            throw new ApiException("网站ID {$id} 不存在", 404);
        }
        return self::mapWebsite($row);
    }

    // 分类下网站（sort ASC）；无存在性校验，无匹配返回 []
    public static function getWebsitesByCategory(int $categoryId): array
    {
        $rows = Db::table('biz_nav_website')->where('categoryId', $categoryId)
            ->orderBy('sort', 'asc')->orderBy('id', 'asc')->get(self::WEBSITE_COLS)->all();
        return array_map([self::class, 'mapWebsite'], $rows);
    }

    // 分类下网站分页：where categoryId，order sort ASC, create_time ASC；take=0 -> 不加 LIMIT
    public static function getWebsitesByCategoryPaging(int $categoryId, int $skip, int $take): array
    {
        $total = (int) Db::table('biz_nav_website')->where('categoryId', $categoryId)->count();
        $q = Db::table('biz_nav_website')->where('categoryId', $categoryId)
            ->orderBy('sort', 'asc')->orderBy('create_time', 'asc');
        if ($take > 0) {
            $q->offset(max(0, $skip))->limit($take);
        }
        $rows = $q->get(self::WEBSITE_COLS)->all();
        return ['rows' => array_map([self::class, 'mapWebsite'], $rows), 'total' => $total];
    }

    // 创建网站：先校验分类存在（404）-> sort=dto.sort||0 -> 插入 -> 返回插入行
    public static function createWebsite(array $dto): array
    {
        self::getCategoryById((int) $dto['categoryId']);
        $now = gmdate('Y-m-d H:i:s');
        $sort = self::sortOrZero($dto['sort'] ?? null);
        // description DB 默认 ''；color 可为 null
        $description = array_key_exists('description', $dto) ? $dto['description'] : '';
        $color = array_key_exists('color', $dto) ? $dto['color'] : null;
        $remark = $dto['remark'] ?? '';
        $id = Db::table('biz_nav_website')->insertGetId([
            'name' => $dto['name'],
            'description' => $description,
            'url' => $dto['url'],
            'color' => $color,
            'sort' => $sort,
            'categoryId' => (int) $dto['categoryId'],
            'create_time' => $now,
            'update_time' => $now,
            'create_by' => '',
            'update_by' => '',
            'remark' => $remark,
        ]);
        return [
            'createTime' => self::toIso($now),
            'updateTime' => self::toIso($now),
            'createBy' => '',
            'updateBy' => '',
            'remark' => $remark,
            'id' => (int) $id,
            'name' => $dto['name'],
            'description' => $description,
            'url' => $dto['url'],
            'color' => $color,
            'sort' => $sort,
            'categoryId' => (int) $dto['categoryId'],
        ];
    }

    // 更新网站：先查（404）-> 若改 categoryId 校验新分类存在（404）-> 合并 -> UPDATE + update_time -> 返回合并行
    public static function updateWebsite(int $id, array $dto): array
    {
        $row = Db::table('biz_nav_website')->where('id', $id)->first();
        if (!$row) {
            throw new ApiException("网站ID {$id} 不存在", 404);
        }
        if (array_key_exists('categoryId', $dto)) {
            self::getCategoryById((int) $dto['categoryId']);
        }
        $now = gmdate('Y-m-d H:i:s');
        $update = ['update_time' => $now];
        foreach (['name', 'description', 'url', 'color', 'sort', 'remark'] as $f) {
            if (array_key_exists($f, $dto)) {
                $update[$f] = $dto[$f];
            }
        }
        if (array_key_exists('categoryId', $dto)) {
            $update['categoryId'] = (int) $dto['categoryId'];
        }
        Db::table('biz_nav_website')->where('id', $id)->update($update);

        $pick = fn ($f, $col) => array_key_exists($f, $dto) ? $dto[$f] : $col;
        return [
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($now),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $pick('remark', $row->remark),
            'id' => (int) $row->id,
            'name' => $pick('name', $row->name),
            'description' => $pick('description', $row->description),
            'url' => $pick('url', $row->url),
            'color' => array_key_exists('color', $dto) ? $dto['color'] : $row->color,
            'sort' => array_key_exists('sort', $dto) ? $dto['sort'] : (int) $row->sort,
            'categoryId' => array_key_exists('categoryId', $dto) ? (int) $dto['categoryId'] : (int) $row->categoryId,
        ];
    }

    // 删网站：先查 404 -> 删除
    public static function deleteWebsiteById(int $id): void
    {
        self::getWebsiteById($id);
        Db::table('biz_nav_website')->where('id', $id)->delete();
    }

    // 批量删网站：无校验，空数组不删，一条 SQL
    public static function deleteWebsiteByIds(array $ids): void
    {
        if (!$ids) {
            return;
        }
        Db::table('biz_nav_website')->whereIn('id', $ids)->delete();
    }

    // 更新排序：UPDATE set sort + update_time=now；id 不存在静默成功（无 404、无 version 校验）
    public static function updateSort(string $type, int $id, int $sort): void
    {
        $table = $type === 'category' ? 'biz_nav_category' : 'biz_nav_website';
        Db::table($table)->where('id', $id)->update([
            'sort' => $sort,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // ========== 组合 / 工具 ==========

    // 完整导航数据：两次查询 + 代码内分组（filter by categoryId），分类与 items 均按 sort ASC，孤儿网站丢弃
    public static function getFullNavData(): array
    {
        $categories = self::getCategories();
        $websites = self::getWebsites();
        $result = [];
        foreach ($categories as $category) {
            $items = [];
            foreach ($websites as $website) {
                if ((int) $website['categoryId'] === (int) $category['id']) {
                    // items 是裁剪投影：无 categoryId / 无时间戳
                    $items[] = [
                        'id' => $website['id'],
                        'name' => $website['name'],
                        'description' => $website['description'],
                        'url' => $website['url'],
                        'color' => $website['color'],
                        'sort' => $website['sort'],
                    ];
                }
            }
            usort($items, fn ($a, $b) => $a['sort'] <=> $b['sort']);
            $result[] = [
                'id' => $category['id'],
                'name' => $category['name'],
                'sort' => $category['sort'],
                'items' => $items,
            ];
        }
        usort($result, fn ($a, $b) => $a['sort'] <=> $b['sort']);
        return $result;
    }

    // 检查 URL：HEAD 请求，状态 200-299 为 true，异常/超时返回 false
    // SSRF：对齐 NestJS 轻量防护（字面量内网黑名单+超时+禁 redirect），不做 DNS/IP-pin（决策见 NestJS nav.service.ts 人工决策标记）
    public static function checkUrl(string $url): bool
    {
        $host = parse_url($url, PHP_URL_HOST);
        if (!$host || self::isBlockedSsrfHost((string) $host)) {
            return false;
        }
        $ch = curl_init();
        curl_setopt_array($ch, [
            CURLOPT_URL => $url,
            CURLOPT_NOBODY => true,
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_FOLLOWLOCATION => false,
            CURLOPT_CONNECTTIMEOUT => 3,
            CURLOPT_TIMEOUT => 5,
            CURLOPT_SSL_VERIFYPEER => false,
            CURLOPT_SSL_VERIFYHOST => 0,
        ]);
        curl_exec($ch);
        $errno = curl_errno($ch);
        $status = (int) curl_getinfo($ch, CURLINFO_HTTP_CODE);
        curl_close($ch);
        if ($errno !== 0) {
            return false;
        }
        return $status >= 200 && $status < 300;
    }

    // 拦截指向本机/内网/云元数据的 host，防 SSRF（字面量判断，不做 DNS 解析；对齐 NestJS isBlockedSsrfHost）
    private static function isBlockedSsrfHost(string $host): bool
    {
        $h = strtolower(trim($host, '[]'));
        if ($h === 'localhost' || $h === '::1' || str_ends_with($h, '.local') || str_ends_with($h, '.internal')) {
            return true;
        }
        if (!preg_match('/^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/', $h, $m)) {
            return false;
        }
        $a = (int) $m[1];
        $b = (int) $m[2];
        if ($a === 0 || $a === 127 || $a === 10) {
            return true;
        }
        if ($a === 172 && $b >= 16 && $b <= 31) {
            return true;
        }
        if ($a === 192 && $b === 168) {
            return true;
        }
        if ($a === 169 && $b === 254) {
            return true;
        }
        return false;
    }

    // 获取图标：取 URL hostname 拼 Google favicon；无效 URL 返回 ''（对齐 new URL().hostname catch）
    public static function getFavicon(string $url): string
    {
        $host = parse_url($url, PHP_URL_HOST);
        if (!$host) {
            return '';
        }
        return "https://www.google.com/s2/favicons?domain={$host}&sz=64";
    }

    // sort = dto.sort || 0（JS 真值语义：null/0/'' 均落 0）
    private static function sortOrZero($sort): int
    {
        return $sort ? (int) $sort : 0;
    }

    // 分类行：snake -> camel，时间 ISO-8601 UTC（不含 version）
    private static function mapCategory(object $row): array
    {
        return [
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
            'id' => (int) $row->id,
            'name' => $row->name,
            'sort' => (int) $row->sort,
        ];
    }

    // 网站行：camel，color 保 null，categoryId int（不含 version）
    private static function mapWebsite(object $row): array
    {
        return [
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
            'id' => (int) $row->id,
            'name' => $row->name,
            'description' => $row->description,
            'url' => $row->url,
            'color' => $row->color,
            'sort' => (int) $row->sort,
            'categoryId' => (int) $row->categoryId,
        ];
    }

    // DB datetime(6) -> ISO-8601 毫秒 + Z（对齐 JS Date.toJSON，µs 截到 ms）；与各模块 toIso 一致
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
