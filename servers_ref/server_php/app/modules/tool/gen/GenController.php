<?php

namespace app\modules\tool\gen;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 代码生成控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log
// 对齐 server/src/modules/tool/gen/gen.controller.ts。无 @RepeatSubmit；GET 端点 demo 环境放行，POST/PUT/DELETE 被 demo 拦
class GenController
{
    // 已导入的生成表分页
    #[RequiresPermissions('tool:gen:list')]
    public function list(Request $request): Response
    {
        [$tableName, $tableComment, $skip, $take] = self::parseListQuery($request, $request->get());
        $result = GenService::list($tableName, $tableComment, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 数据库待导入表分页（手动分页，take 缺省回退 10）
    #[RequiresPermissions('tool:gen:list')]
    public function dbList(Request $request): Response
    {
        [$tableName, $tableComment, $skip, $take] = self::parseListQuery($request, $request->get());
        $result = GenService::listDbTables($tableName, $tableComment, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 预览生成代码：DataObj.create(map) -> data:{相对路径:源码}
    #[RequiresPermissions('tool:gen:preview')]
    public function preview(Request $request, $tableId): Response
    {
        $map = GenService::preview((int) $tableId);
        return Result::data($map);
    }

    // 生成代码到磁盘：DataObj.create({path}) -> data:{path}
    #[RequiresPermissions('tool:gen:code')]
    #[OperLog(title: '代码生成', businessType: BusinessType::OTHER)]
    public function genCode(Request $request, $tableName): Response
    {
        $result = GenService::genCode((string) $tableName);
        return Result::data($result);
    }

    // 同步数据库结构 -> void
    #[RequiresPermissions('tool:gen:edit')]
    public function synchDb(Request $request, $tableName): Response
    {
        GenService::synchDb((string) $tableName);
        return Result::ok();
    }

    // 表 + 字段详情（editTable 用）：DataObj.create({info,rows,tables}) -> data:{info,rows,tables}
    // 注意路由顺序：本 catch-all GET /{tableId} 必须最后注册（见 routes.php，{tableId:\d+} 约束）
    #[RequiresPermissions('tool:gen:query')]
    public function getInfo(Request $request, $tableId): Response
    {
        $table = GenService::getInfo((int) $tableId);
        $rows = $table['columns'] ?? [];
        return Result::data(['info' => $table, 'rows' => $rows, 'tables' => []]);
    }

    // 导入表（tables=a,b 查询参数，非 body）-> void
    #[RequiresPermissions('tool:gen:import')]
    #[OperLog(title: '代码生成', businessType: BusinessType::IMPORT)]
    public function importTable(Request $request): Response
    {
        $tables = (string) ($request->get('tables') ?? '');
        $names = array_values(array_filter(explode(',', $tables), fn ($s) => $s !== ''));
        GenService::importTables($names);
        return Result::ok();
    }

    // 修改生成配置（表 + 字段）-> void
    #[RequiresPermissions('tool:gen:edit')]
    #[OperLog(title: '代码生成', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        $dto = $request->post();
        GenService::update(is_array($dto) ? $dto : []);
        return Result::ok();
    }

    // 删除生成配置（tableIds=a,b 路径参数）-> void
    #[RequiresPermissions('tool:gen:remove')]
    #[OperLog(title: '代码生成', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $tableIds): Response
    {
        GenService::delete(explode(',', (string) $tableIds));
        return Result::ok();
    }

    // 解析 list/dbList 过滤 + 分页：pageNum/pageSize 缺省 0（复刻 PaginationPipe），dbList 端在 service 内对 take 回退 10
    private static function parseListQuery(Request $request, $src): array
    {
        $src = is_array($src) ? $src : [];
        $tableName = isset($src['tableName']) ? (string) $src['tableName'] : '';
        $tableComment = isset($src['tableComment']) ? (string) $src['tableComment'] : '';
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        $take = $pageSize;
        return [$tableName, $tableComment, $skip, $take];
    }
}
