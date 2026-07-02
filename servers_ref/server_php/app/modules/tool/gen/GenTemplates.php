<?php

namespace app\modules\tool\gen;

// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串
// 产物面向本仓技术栈：PHP/Webman 后端(Service/Controller/routes，照 system/post 形态) + Vue3/ElementPlus 前端 + 菜单 SQL
// table/columns 均为关联数组（camelCase 键），与 service 取出的行一致
class GenTemplates
{
    // 构造渲染上下文（对应 buildCtx）
    private static function buildCtx(array $table, array $columns): array
    {
        $className = ($table['className'] ?? '') ?: GenUtils::toPascalCase(GenUtils::stripTablePrefix($table['tableName'] ?? ''));
        $businessName = ($table['businessName'] ?? '') ?: GenUtils::toCamelCase(GenUtils::stripTablePrefix($table['tableName'] ?? ''));
        $moduleName = ($table['moduleName'] ?? '') ?: 'system';
        $functionName = ($table['functionName'] ?? '') ?: (($table['tableComment'] ?? '') ?: $className);
        $pk = null;
        foreach ($columns as $col) {
            if (($col['isPk'] ?? '0') === '1') {
                $pk = $col;
                break;
            }
        }
        if ($pk === null) {
            $pk = $columns[0] ?? null;
        }
        $entityVar = $className === '' ? '' : strtolower(substr($className, 0, 1)) . substr($className, 1);
        return [
            'table' => $table,
            'columns' => $columns,
            'className' => $className,
            'entityVar' => $entityVar,
            'businessName' => $businessName,
            'moduleName' => $moduleName,
            'functionName' => $functionName,
            'routePath' => "$moduleName/$businessName",
            'perm' => "$moduleName:$businessName",
            'pk' => $pk,
            'pkField' => $pk ? ($pk['javaField'] ?? 'id') : 'id',
        ];
    }

    // 去单引号 + 换行（写入生成代码/SQL 前清洗，对齐 safe()）
    private static function safe(?string $str): string
    {
        $str = $str ?? '';
        return str_replace(["'", "\n"], ['', ' '], $str);
    }

    // 业务列：剔除主键与基类列
    private static function bizColumns(array $columns): array
    {
        return array_values(array_filter($columns, fn ($c) => ($c['isPk'] ?? '0') !== '1' && !GenUtils::isBaseColumn($c['columnName'] ?? '')));
    }

    // 取列字段（缺省安全）
    private static function f(array $col, string $key, string $default = ''): string
    {
        $v = $col[$key] ?? $default;
        return $v === null ? $default : (string) $v;
    }

    // 列是否数值类型（用于 PHP 端 (int) 转换与 is_numeric 校验）
    private static function isNumberCol(array $col): bool
    {
        return in_array(self::f($col, 'javaType'), ['Long', 'Integer', 'Double', 'BigDecimal'], true);
    }

    // ========== service（PHP/Webman，照 system/post 形态）==========
    public static function renderService(array $table, array $columns): string
    {
        $ctx = self::buildCtx($table, $columns);
        $tableName = $table['tableName'] ?? '';
        $pkCol = self::f($ctx['pk'] ?? [], 'columnName') ?: 'id';
        $pkField = $ctx['pkField'];
        $bizCols = self::bizColumns($columns);
        $queryCols = array_values(array_filter($columns, fn ($c) => ($c['isQuery'] ?? '0') === '1' && ($c['isPk'] ?? '0') !== '1'));
        // list 输出列 = 主键 + isList 业务列；详情列 = 主键 + 全部业务列
        $listCols = array_values(array_filter($columns, fn ($c) => ($c['isList'] ?? '0') === '1' && ($c['isPk'] ?? '0') !== '1' && !GenUtils::isBaseColumn($c['columnName'] ?? '')));
        // 写入列 = 业务列 ∩ (isInsert 或 isEdit)
        $writeCols = array_values(array_filter($bizCols, fn ($c) => ($c['isInsert'] ?? '0') === '1' || ($c['isEdit'] ?? '0') === '1'));

        $l = [];
        $l[] = '<?php';
        $l[] = '';
        $l[] = "namespace app\\modules\\{$ctx['moduleName']}\\{$ctx['businessName']};";
        $l[] = '';
        $l[] = 'use support\\Db;';
        $l[] = 'use app\\common\\ApiException;';
        $l[] = '';
        $l[] = "// {$ctx['functionName']}服务：静态方法 + query builder，create_time/update_time 用 gmdate UTC，无 ORM 关系";
        $l[] = "// 表名 {$tableName}，主键 {$pkCol}";
        $l[] = "class {$ctx['className']}Service";
        $l[] = '{';
        // 分页查询
        $l[] = '    // 分页查询：count + rows 双查；take<=0 复刻 TypeORM LIMIT 0（返回空 rows，total 真实）';
        $l[] = '    public static function list(array $filter, int $skip, int $take): array';
        $l[] = '    {';
        $l[] = '        $build = function () use ($filter) {';
        $l[] = "            \$q = Db::table('{$tableName}');";
        foreach ($queryCols as $col) {
            $cn = self::f($col, 'columnName');
            $jf = self::f($col, 'javaField');
            if (self::f($col, 'queryType') === 'LIKE') {
                $l[] = "            if (!empty(\$filter['{$jf}'])) {";
                $l[] = "                \$q->where('{$cn}', 'like', '%' . \$filter['{$jf}'] . '%');";
                $l[] = '            }';
            } else {
                $l[] = "            if (!empty(\$filter['{$jf}'])) {";
                $l[] = "                \$q->where('{$cn}', \$filter['{$jf}']);";
                $l[] = '            }';
            }
        }
        $l[] = '            return $q;';
        $l[] = '        };';
        $l[] = '        $total = (int) $build()->count();';
        $l[] = "        \$rowsQuery = \$build()->orderBy('{$pkCol}', 'desc');";
        $l[] = '        if ($take <= 0) {';
        $l[] = "            return ['rows' => [], 'total' => \$total];";
        $l[] = '        }';
        // select 列
        $selectCols = array_merge([$pkCol], array_map(fn ($c) => self::f($c, 'columnName'), $listCols), ['create_time']);
        $selectCols = array_values(array_unique($selectCols));
        $selectStr = "['" . implode("', '", $selectCols) . "']";
        $l[] = "        \$rows = \$rowsQuery->offset(\$skip)->limit(\$take)->get({$selectStr})->all();";
        $l[] = "        return ['rows' => array_map([self::class, 'mapListRow'], \$rows), 'total' => \$total];";
        $l[] = '    }';
        $l[] = '';
        // findById
        $l[] = '    // 通过 id 查找（全列）；不存在返回 null（与 NestJS findById 一致，不抛错）';
        $l[] = "    public static function findById(int \${$pkField}): ?array";
        $l[] = '    {';
        $l[] = "        \$row = Db::table('{$tableName}')->where('{$pkCol}', \${$pkField})->first();";
        $l[] = '        return $row ? self::mapDetailRow($row) : null;';
        $l[] = '    }';
        $l[] = '';
        // addOrUpdate
        $l[] = '    // 新增或编辑：有主键走更新分支（先查存在性），无则插入；时间取服务端 UTC';
        $l[] = '    public static function addOrUpdate(array $dto): void';
        $l[] = '    {';
        $l[] = "        \$now = gmdate('Y-m-d H:i:s');";
        $l[] = "        \${$pkField} = \$dto['{$pkField}'] ?? null;";
        $l[] = "        if (\${$pkField}) {";
        $l[] = "            \$exist = self::findById((int) \${$pkField});";
        $l[] = '            if (!$exist) {';
        $l[] = "                throw new ApiException('{$ctx['functionName']}不存在');";
        $l[] = '            }';
        $l[] = "            Db::table('{$tableName}')->where('{$pkCol}', (int) \${$pkField})->update([";
        foreach ($writeCols as $col) {
            $cn = self::f($col, 'columnName');
            $jf = self::f($col, 'javaField');
            $l[] = "                '{$cn}' => \$dto['{$jf}'] ?? " . (self::isNumberCol($col) ? '0' : "''") . ',';
        }
        $l[] = "                'update_by' => \$dto['updateBy'] ?? '',";
        $l[] = "                'update_time' => \$now,";
        $l[] = '            ]);';
        $l[] = '            return;';
        $l[] = '        }';
        $l[] = "        Db::table('{$tableName}')->insert([";
        foreach ($writeCols as $col) {
            $cn = self::f($col, 'columnName');
            $jf = self::f($col, 'javaField');
            $l[] = "            '{$cn}' => \$dto['{$jf}'] ?? " . (self::isNumberCol($col) ? '0' : "''") . ',';
        }
        $l[] = "            'create_by' => \$dto['createBy'] ?? '',";
        $l[] = "            'update_by' => \$dto['updateBy'] ?? '',";
        $l[] = "            'create_time' => \$now,";
        $l[] = "            'update_time' => \$now,";
        $l[] = '        ]);';
        $l[] = '    }';
        $l[] = '';
        // delete
        $l[] = '    // 通过 id 数组硬删除';
        $l[] = '    public static function delete(array $ids): void';
        $l[] = '    {';
        $l[] = "        \$ids = array_values(array_filter(array_map('intval', \$ids), fn (\$v) => \$v > 0));";
        $l[] = '        if (!$ids) {';
        $l[] = '            return;';
        $l[] = '        }';
        $l[] = "        Db::table('{$tableName}')->whereIn('{$pkCol}', \$ids)->delete();";
        $l[] = '    }';
        $l[] = '';
        // mapListRow
        $l[] = '    // list 行：snake_case -> camelCase，时间转 ISO-8601 UTC（对齐 TypeORM Date.toJSON）';
        $l[] = '    private static function mapListRow(object $row): array';
        $l[] = '    {';
        $l[] = '        return [';
        $l[] = "            '{$pkField}' => \$row->{$pkCol},";
        foreach ($listCols as $col) {
            $cn = self::f($col, 'columnName');
            $jf = self::f($col, 'javaField');
            if (self::f($col, 'javaType') === 'Date') {
                $l[] = "            '{$jf}' => self::toIso(\$row->{$cn}),";
            } else {
                $l[] = "            '{$jf}' => \$row->{$cn},";
            }
        }
        $l[] = "            'createTime' => self::toIso(\$row->create_time),";
        $l[] = '        ];';
        $l[] = '    }';
        $l[] = '';
        // mapDetailRow
        $l[] = '    // 详情行：全列 camelCase（不含 version，select:false），时间转 ISO-8601 UTC';
        $l[] = '    private static function mapDetailRow(object $row): array';
        $l[] = '    {';
        $l[] = '        return [';
        $l[] = "            '{$pkField}' => \$row->{$pkCol},";
        foreach ($bizCols as $col) {
            $cn = self::f($col, 'columnName');
            $jf = self::f($col, 'javaField');
            if (self::f($col, 'javaType') === 'Date') {
                $l[] = "            '{$jf}' => self::toIso(\$row->{$cn}),";
            } else {
                $l[] = "            '{$jf}' => \$row->{$cn},";
            }
        }
        $l[] = "            'createTime' => self::toIso(\$row->create_time),";
        $l[] = "            'updateTime' => self::toIso(\$row->update_time),";
        $l[] = "            'createBy' => \$row->create_by,";
        $l[] = "            'updateBy' => \$row->update_by,";
        $l[] = '        ];';
        $l[] = '    }';
        $l[] = '';
        // toIso（照 PostService）
        $l[] = '    // DB datetime(6) -> ISO-8601 毫秒 + Z（与各模块 toIso 一致，保持输出统一）';
        $l[] = '    private static function toIso(?string $dt): ?string';
        $l[] = '    {';
        $l[] = '        if (!$dt) {';
        $l[] = '            return null;';
        $l[] = '        }';
        $l[] = "        \$t = strtotime(\$dt . ' UTC');";
        $l[] = '        $ms = 0;';
        $l[] = "        if (str_contains(\$dt, '.')) {";
        $l[] = "            \$frac = substr(strrchr(\$dt, '.'), 1);";
        $l[] = "            \$ms = (int) substr(str_pad(\$frac, 3, '0'), 0, 3);";
        $l[] = '        }';
        $l[] = "        return gmdate('Y-m-d\\TH:i:s', \$t) . sprintf('.%03dZ', \$ms);";
        $l[] = '    }';
        $l[] = '}';
        $l[] = '';
        return implode("\n", $l);
    }

    // ========== controller（PHP/Webman 薄壳，照 system/post 形态）==========
    public static function renderController(array $table, array $columns): string
    {
        $ctx = self::buildCtx($table, $columns);
        $svc = "{$ctx['className']}Service";
        $pkField = $ctx['pkField'];
        $pkParam = $pkField;
        $pkParams = $pkField . 's';
        $bizCols = self::bizColumns($columns);
        $queryCols = array_values(array_filter($columns, fn ($c) => ($c['isQuery'] ?? '0') === '1' && ($c['isPk'] ?? '0') !== '1'));
        // 写入字段 = 业务列 ∩ (isInsert 或 isEdit)
        $writeCols = array_values(array_filter($bizCols, fn ($c) => ($c['isInsert'] ?? '0') === '1' || ($c['isEdit'] ?? '0') === '1'));
        $requiredCols = array_values(array_filter($writeCols, fn ($c) => self::f($c, 'isRequired') === '1'));

        $l = [];
        $l[] = '<?php';
        $l[] = '';
        $l[] = "namespace app\\modules\\{$ctx['moduleName']}\\{$ctx['businessName']};";
        $l[] = '';
        $l[] = 'use support\\Redis;';
        $l[] = 'use support\\Response;';
        $l[] = 'use app\\common\\Request;';
        $l[] = 'use app\\common\\Result;';
        $l[] = 'use app\\common\\RedisKeys;';
        $l[] = 'use app\\common\\ApiException;';
        $l[] = 'use app\\common\\BusinessType;';
        $l[] = 'use app\\common\\attributes\\RepeatSubmit;';
        $l[] = 'use app\\common\\attributes\\RequiresPermissions;';
        $l[] = 'use app\\common\\attributes\\OperLog;';
        $l[] = '';
        $l[] = "// {$ctx['functionName']}管理控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log/@RepeatSubmit";
        $l[] = "class {$ctx['className']}Controller";
        $l[] = '{';
        // list
        $l[] = '    // 分页查询';
        $l[] = "    #[RequiresPermissions('{$ctx['perm']}:query')]";
        $l[] = '    public function list(Request $request): Response';
        $l[] = '    {';
        $l[] = '        [$filter, $skip, $take] = self::parseListQuery($request->get());';
        $l[] = "        \$result = {$svc}::list(\$filter, \$skip, \$take);";
        $l[] = "        return Result::page(\$result['rows'], \$result['total']);";
        $l[] = '    }';
        $l[] = '';
        // one
        $l[] = '    // 通过 id 查询；不存在返回 data:null（不抛错）';
        $l[] = "    #[RequiresPermissions('{$ctx['perm']}:query')]";
        $l[] = "    public function one(Request \$request, \${$pkParam}): Response";
        $l[] = '    {';
        $l[] = "        \$data = {$svc}::findById((int) \${$pkParam});";
        $l[] = '        return Result::data($data);';
        $l[] = '    }';
        $l[] = '';
        // add
        $l[] = '    // 新增';
        $l[] = '    #[RepeatSubmit]';
        $l[] = "    #[RequiresPermissions('{$ctx['perm']}:add')]";
        $l[] = "    #[OperLog(title: '{$ctx['functionName']}', businessType: BusinessType::INSERT)]";
        $l[] = '    public function add(Request $request): Response';
        $l[] = '    {';
        $l[] = '        $dto = self::validateBody($request, false);';
        $l[] = '        $userName = self::currentUserName($request);';
        $l[] = "        \$dto['createBy'] = \$dto['updateBy'] = \$userName;";
        $l[] = "        {$svc}::addOrUpdate(\$dto);";
        $l[] = '        return Result::ok();';
        $l[] = '    }';
        $l[] = '';
        // update
        $l[] = '    // 修改';
        $l[] = '    #[RepeatSubmit]';
        $l[] = "    #[RequiresPermissions('{$ctx['perm']}:edit')]";
        $l[] = "    #[OperLog(title: '{$ctx['functionName']}', businessType: BusinessType::UPDATE)]";
        $l[] = '    public function update(Request $request): Response';
        $l[] = '    {';
        $l[] = '        $dto = self::validateBody($request, true);';
        $l[] = "        \$dto['updateBy'] = self::currentUserName(\$request);";
        $l[] = "        {$svc}::addOrUpdate(\$dto);";
        $l[] = '        return Result::ok();';
        $l[] = '    }';
        $l[] = '';
        // delete
        $l[] = '    // 删除：逗号分隔 id 硬删除';
        $l[] = "    #[RequiresPermissions('{$ctx['perm']}:remove')]";
        $l[] = "    #[OperLog(title: '{$ctx['functionName']}', businessType: BusinessType::DELETE)]";
        $l[] = "    public function delete(Request \$request, \${$pkParams}): Response";
        $l[] = '    {';
        $l[] = "        {$svc}::delete(explode(',', (string) \${$pkParams}));";
        $l[] = '        return Result::ok();';
        $l[] = '    }';
        $l[] = '';
        // currentUserName
        $l[] = '    // 从 Redis 取当前用户名（对齐 NestJS UserInfoPipe）';
        $l[] = '    private static function currentUserName(Request $request): string';
        $l[] = '    {';
        $l[] = '        $name = Redis::get(RedisKeys::adminName($request->userId));';
        $l[] = "        return (\$name === null || \$name === false) ? '' : (string) \$name;";
        $l[] = '    }';
        $l[] = '';
        // validateBody
        $l[] = '    // 校验请求体：whitelist 取写入字段，必填校验；isUpdate 时主键必填';
        $l[] = '    private static function validateBody(Request $request, bool $isUpdate): array';
        $l[] = '    {';
        $l[] = '        $dto = [';
        foreach ($writeCols as $col) {
            $jf = self::f($col, 'javaField');
            if (self::isNumberCol($col)) {
                $l[] = "            '{$jf}' => is_numeric(\$request->post('{$jf}')) ? (int) \$request->post('{$jf}') : 0,";
            } else {
                $l[] = "            '{$jf}' => is_string(\$request->post('{$jf}')) ? \$request->post('{$jf}') : '',";
            }
        }
        $l[] = '        ];';
        // 必填校验
        foreach ($requiredCols as $col) {
            $jf = self::f($col, 'javaField');
            $cc = self::safe(self::f($col, 'columnComment')) ?: $jf;
            if (self::isNumberCol($col)) {
                $l[] = "        if (!is_numeric(\$request->post('{$jf}'))) {";
            } else {
                $l[] = "        if (\$dto['{$jf}'] === '') {";
            }
            $l[] = "            throw new ApiException('{$cc}不能为空', 400);";
            $l[] = '        }';
        }
        $l[] = '        if ($isUpdate) {';
        $l[] = "            \${$pkField} = \$request->post('{$pkField}');";
        $l[] = "            if (!is_numeric(\${$pkField})) {";
        $l[] = "                throw new ApiException('参数校验失败', 400);";
        $l[] = '            }';
        $l[] = "            \$dto['{$pkField}'] = (int) \${$pkField};";
        $l[] = '        }';
        $l[] = '        return $dto;';
        $l[] = '    }';
        $l[] = '';
        // parseListQuery
        $l[] = '    // 解析 list 过滤 + 分页：pageSize 缺省时 take=0（复刻 TypeORM LIMIT 0）';
        $l[] = '    private static function parseListQuery($src): array';
        $l[] = '    {';
        $l[] = '        $src = is_array($src) ? $src : [];';
        $l[] = '        $filter = [';
        foreach ($queryCols as $col) {
            $jf = self::f($col, 'javaField');
            $l[] = "            '{$jf}' => isset(\$src['{$jf}']) ? (string) \$src['{$jf}'] : '',";
        }
        $l[] = '        ];';
        $l[] = "        \$pageNum = isset(\$src['pageNum']) && is_numeric(\$src['pageNum']) ? (int) \$src['pageNum'] : 0;";
        $l[] = "        \$pageSize = isset(\$src['pageSize']) && is_numeric(\$src['pageSize']) ? (int) \$src['pageSize'] : 0;";
        $l[] = '        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;';
        $l[] = '        $take = $pageSize;';
        $l[] = '        return [$filter, $skip, $take];';
        $l[] = '    }';
        $l[] = '}';
        $l[] = '';
        return implode("\n", $l);
    }

    // ========== routes（PHP/Webman，照 system/post 形态）==========
    // 模块相对路径，参数路由必须排在静态/前缀段路由之后，避免被吞掉
    public static function renderRoutes(array $table, array $columns): string
    {
        $ctx = self::buildCtx($table, $columns);
        $p = '/' . $ctx['routePath'];
        $cls = "{$ctx['className']}Controller";
        $pkParam = $ctx['pkField'];
        $pkParams = $ctx['pkField'] . 's';
        $l = [];
        $l[] = '<?php';
        $l[] = '';
        $l[] = 'use Webman\\Route;';
        $l[] = "use app\\modules\\{$ctx['moduleName']}\\{$ctx['businessName']}\\{$cls};";
        $l[] = '';
        $l[] = '// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀';
        $l[] = '// 具体路由（/list）必须在参数路由之前注册，避免被参数路由捕获';
        $l[] = "Route::get('{$p}/list', [{$cls}::class, 'list']);";
        $l[] = "Route::post('{$p}', [{$cls}::class, 'add']);";
        $l[] = "Route::put('{$p}', [{$cls}::class, 'update']);";
        $l[] = "Route::get('{$p}/{{$pkParam}}', [{$cls}::class, 'one']);";
        $l[] = "Route::delete('{$p}/{{$pkParams}}', [{$cls}::class, 'delete']);";
        $l[] = '';
        return implode("\n", $l);
    }

    // ========== 前端 api（就地 http_api.js，目标 PHP 后端，URL 带 /api-php 前缀）==========
    public static function renderApi(array $table, array $columns): string
    {
        $ctx = self::buildCtx($table, $columns);
        $c = $ctx['className'];
        // 目标 PHP 后端：路由挂在 /api-php 前缀下（config/route.php 全局 group）
        $p = 'api-php/' . $ctx['routePath'];
        $lines = [];
        $lines[] = "import request from '@/libs/request'";
        $lines[] = '';
        $lines[] = "// {$ctx['functionName']}";
        $lines[] = "export const list{$c} = (params) => request({ url: '/{$p}/list', method: 'GET', params })";
        $lines[] = "export const get" . $c . " = (id) => request({ url: `/" . $p . "/\${id}`, method: 'GET' })";
        $lines[] = "export const add{$c} = (data) => request({ url: '/{$p}', method: 'POST', data })";
        $lines[] = "export const update{$c} = (data) => request({ url: '/{$p}', method: 'PUT', data })";
        $lines[] = "export const del" . $c . " = (ids) => request({ url: `/" . $p . "/\${ids}`, method: 'DELETE' })";
        $lines[] = '';
        return implode("\n", $lines);
    }

    // ========== 前端 Vue 页面（Element Plus + script setup）==========
    public static function renderVue(array $table, array $columns): string
    {
        $ctx = self::buildCtx($table, $columns);
        $c = $ctx['className'];
        $queryCols = array_values(array_filter($columns, fn ($col) => ($col['isQuery'] ?? '0') === '1' && ($col['isPk'] ?? '0') !== '1'));
        $listCols = array_values(array_filter($columns, fn ($col) => ($col['isList'] ?? '0') === '1' && ($col['isPk'] ?? '0') !== '1'));
        $formCols = array_values(array_filter($columns, fn ($col) => (($col['isInsert'] ?? '0') === '1' || ($col['isEdit'] ?? '0') === '1') && ($col['isPk'] ?? '0') !== '1'));
        $l = [];
        $l[] = '<template>';
        $l[] = '  <div class="app-container">';
        // 搜索
        $l[] = '    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">';
        foreach ($queryCols as $col) {
            $jf = self::f($col, 'javaField');
            $cc = self::safe(self::f($col, 'columnComment'));
            $l[] = "      <el-form-item label=\"{$cc}\" prop=\"{$jf}\">";
            $l[] = "        <el-input v-model=\"queryParams.{$jf}\" placeholder=\"请输入{$cc}\" clearable @keyup.enter=\"handleQuery\" />";
            $l[] = '      </el-form-item>';
        }
        $l[] = '      <el-form-item>';
        $l[] = '        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>';
        $l[] = '        <el-button icon="Refresh" @click="resetQuery">重置</el-button>';
        $l[] = '      </el-form-item>';
        $l[] = '    </el-form>';
        // 操作栏
        $l[] = '    <el-row :gutter="10" class="mb8">';
        $l[] = "      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['{$ctx['perm']}:add']\">新增</el-button></el-col>";
        $l[] = "      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['{$ctx['perm']}:remove']\">删除</el-button></el-col>";
        $l[] = '    </el-row>';
        // 表格
        $l[] = '    <el-table v-loading="loading" :data="list" @selection-change="handleSelectionChange">';
        $l[] = '      <el-table-column type="selection" width="55" align="center" />';
        foreach ($listCols as $col) {
            $jf = self::f($col, 'javaField');
            $cc = self::safe(self::f($col, 'columnComment'));
            $l[] = "      <el-table-column label=\"{$cc}\" align=\"center\" prop=\"{$jf}\" />";
        }
        $l[] = '      <el-table-column label="操作" align="center" width="160">';
        $l[] = '        <template #default="scope">';
        $l[] = "          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['{$ctx['perm']}:edit']\">修改</el-button>";
        $l[] = "          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['{$ctx['perm']}:remove']\">删除</el-button>";
        $l[] = '        </template>';
        $l[] = '      </el-table-column>';
        $l[] = '    </el-table>';
        $l[] = '    <pagination v-show="total > 0" :total="total" v-model:page="queryParams.pageNum" v-model:limit="queryParams.pageSize" @pagination="getList" />';
        // 弹窗
        $l[] = '    <el-dialog :title="title" v-model="open" width="500px" append-to-body>';
        $l[] = '      <el-form ref="formRef" :model="form" :rules="rules" label-width="100px">';
        foreach ($formCols as $col) {
            $jf = self::f($col, 'javaField');
            $cc = self::safe(self::f($col, 'columnComment'));
            $l[] = "        <el-form-item label=\"{$cc}\" prop=\"{$jf}\">";
            if (self::f($col, 'htmlType') === 'textarea') {
                $l[] = "          <el-input v-model=\"form.{$jf}\" type=\"textarea\" placeholder=\"请输入{$cc}\" />";
            } else {
                $l[] = "          <el-input v-model=\"form.{$jf}\" placeholder=\"请输入{$cc}\" />";
            }
            $l[] = '        </el-form-item>';
        }
        $l[] = '      </el-form>';
        $l[] = '      <template #footer>';
        $l[] = '        <el-button type="primary" @click="submitForm">确 定</el-button>';
        $l[] = '        <el-button @click="cancel">取 消</el-button>';
        $l[] = '      </template>';
        $l[] = '    </el-dialog>';
        $l[] = '  </div>';
        $l[] = '</template>';
        $l[] = '';
        // script
        $l[] = '<script setup>';
        $l[] = "import { list{$c}, get{$c}, add{$c}, update{$c}, del{$c} } from './http_api'";
        $l[] = '';
        $l[] = 'const { proxy } = getCurrentInstance()';
        $l[] = 'const list = ref([])';
        $l[] = 'const open = ref(false)';
        $l[] = 'const loading = ref(true)';
        $l[] = 'const showSearch = ref(true)';
        $l[] = 'const ids = ref([])';
        $l[] = 'const total = ref(0)';
        $l[] = "const title = ref('')";
        $qInit = implode(', ', array_map(fn ($qc) => self::f($qc, 'javaField') . ': undefined', $queryCols));
        $l[] = "const queryParams = ref({ pageNum: 1, pageSize: 10" . ($qInit !== '' ? ', ' . $qInit : '') . " })";
        $l[] = 'const form = ref({})';
        $l[] = 'const formRef = ref()';
        $l[] = 'const queryRef = ref()';
        $l[] = 'const rules = {}';
        $l[] = '';
        $l[] = 'function getList() {';
        $l[] = '  loading.value = true';
        $l[] = "  list{$c}(queryParams.value).then((response) => {";
        $l[] = '    list.value = response.rows';
        $l[] = '    total.value = response.total';
        $l[] = '    loading.value = false';
        $l[] = '  })';
        $l[] = '}';
        $l[] = 'function handleQuery() { queryParams.value.pageNum = 1; getList() }';
        $l[] = 'function resetQuery() { proxy.resetForm("queryRef"); handleQuery() }';
        $l[] = 'function handleSelectionChange(selection) { ids.value = selection.map((item) => item.' . $ctx['pkField'] . ') }';
        $l[] = 'function reset() { form.value = {}; proxy.resetForm("formRef") }';
        $l[] = 'function cancel() { open.value = false; reset() }';
        $l[] = 'function handleAdd() { reset(); open.value = true; title.value = "新增' . $ctx['functionName'] . '" }';
        $l[] = 'function handleUpdate(row) {';
        $l[] = '  reset()';
        $l[] = "  get{$c}(row.{$ctx['pkField']}).then((response) => { form.value = response.data; open.value = true; title.value = \"修改{$ctx['functionName']}\" })";
        $l[] = '}';
        $l[] = 'function submitForm() {';
        $l[] = '  formRef.value.validate((valid) => {';
        $l[] = '    if (!valid) return';
        $l[] = "    const action = form.value.{$ctx['pkField']} ? update{$c} : add{$c}";
        $l[] = '    action(form.value).then(() => {';
        $l[] = '      proxy.$modal.msgSuccess(form.value.' . $ctx['pkField'] . ' ? "修改成功" : "新增成功")';
        $l[] = '      open.value = false';
        $l[] = '      getList()';
        $l[] = '    })';
        $l[] = '  })';
        $l[] = '}';
        $l[] = 'function handleDelete(row) {';
        $l[] = "  const delIds = row ? [row.{$ctx['pkField']}] : ids.value";
        $l[] = '  proxy.$modal.confirm("确认删除选中的' . $ctx['functionName'] . '？").then(() => {';
        $l[] = "    return del{$c}(delIds.join(\",\"))";
        $l[] = '  }).then(() => { getList(); proxy.$modal.msgSuccess("删除成功") }).catch(() => {})';
        $l[] = '}';
        $l[] = '';
        $l[] = 'getList()';
        $l[] = '</script>';
        $l[] = '';
        return implode("\n", $l);
    }

    // ========== 菜单 SQL ==========
    public static function renderSql(array $table, array $columns): string
    {
        $ctx = self::buildCtx($table, $columns);
        $parent = $table['parentMenuId'] ?? null;
        $parent = $parent ? $parent : 0;
        $l = [];
        $l[] = "-- {$ctx['functionName']} 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）";
        $l[] = '-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面';
        $l[] = "INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)";
        $l[] = "VALUES ('{$ctx['functionName']}', {$parent}, 1, '{$ctx['businessName']}', '{$ctx['moduleName']}/{$ctx['businessName']}/index', 'C', '{$ctx['perm']}:list', '#');";
        $l[] = '-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id';
        $l[] = "-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES";
        $l[] = "--   ('{$ctx['functionName']}查询', @menuId, 1, 'F', '{$ctx['perm']}:query'),";
        $l[] = "--   ('{$ctx['functionName']}新增', @menuId, 2, 'F', '{$ctx['perm']}:add'),";
        $l[] = "--   ('{$ctx['functionName']}修改', @menuId, 3, 'F', '{$ctx['perm']}:edit'),";
        $l[] = "--   ('{$ctx['functionName']}删除', @menuId, 4, 'F', '{$ctx['perm']}:remove');";
        $l[] = '';
        return implode("\n", $l);
    }

    // 生成全部产物：返回 { 相对路径: 源码 }
    // 后端为 PHP/Webman（servers_ref/server_php/app/modules/<module>/<business>/ 形态），前端为 Vue3
    public static function renderAll(array $table, array $columns): array
    {
        $ctx = self::buildCtx($table, $columns);
        $base = "{$ctx['moduleName']}/{$ctx['businessName']}";
        $cls = $ctx['className'];
        return [
            // 后端：直接对应 app/modules/<module>/<business>/ 目录，可整目录拷入 servers_ref/server_php
            "servers_ref/server_php/{$base}/{$cls}Service.php" => self::renderService($table, $columns),
            "servers_ref/server_php/{$base}/{$cls}Controller.php" => self::renderController($table, $columns),
            "servers_ref/server_php/{$base}/routes.php" => self::renderRoutes($table, $columns),
            // 前端：对应 server_admin_ui/src/views/<module>/<business>/
            "ui/views/{$base}/index.vue" => self::renderVue($table, $columns),
            "ui/views/{$base}/http_api.js" => self::renderApi($table, $columns),
            // 菜单 + 权限 SQL
            "sql/{$ctx['businessName']}_menu.sql" => self::renderSql($table, $columns),
        ];
    }
}
