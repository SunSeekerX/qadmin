<?php

namespace app\modules\system\config;

use support\Response;
use support\Redis;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\Pagination;
use app\common\RedisKeys;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;
use app\common\attributes\RepeatSubmit;

// 参数设置控制器（薄壳）。鉴权/权限/防重/演示/操作日志均由全局中间件按 attributes 处理
class ConfigController
{
    // 新增参数
    #[RepeatSubmit]
    #[OperLog(title: '参数设置', businessType: BusinessType::INSERT)]
    #[RequiresPermissions('system:config:add')]
    public function add(Request $request): Response
    {
        $userName = self::userName($request->userId);
        $dto = self::bodyDto($request);
        $dto['createBy'] = $dto['updateBy'] = $userName;
        ConfigService::addOrUpdate($dto);
        return Result::ok();
    }

    // 分页查询参数列表
    #[RequiresPermissions('system:config:query')]
    public function list(Request $request): Response
    {
        $page = Pagination::of($request);
        $result = ConfigService::list(self::queryFilter($request), $page->offset, $page->pageSize);
        return Result::page($result['rows'], $result['total']);
    }

    // 清除缓存（对齐 NestJS，挂 config:remove）
    #[OperLog(title: '参数设置', businessType: BusinessType::CLEAN)]
    #[RequiresPermissions('system:config:remove')]
    public function refreshCache(Request $request): Response
    {
        ConfigService::refreshCache();
        return Result::ok();
    }

    // 通过 configKey 查询参数（缓存查询，返回字符串值）；挂 config:query 防任意账号按 key 读敏感配置（如 mon_diag_api_key）
    #[RequiresPermissions('system:config:query')]
    public function oneByConfigKey(Request $request, string $configKey): Response
    {
        return Result::data(ConfigService::lazyFindByConfigKey($configKey));
    }

    // 通过 id 查询参数（未找到 data:null，code 200）
    #[RequiresPermissions('system:config:query')]
    public function one(Request $request, string $configId): Response
    {
        return Result::data(ConfigService::findById((int) $configId));
    }

    // 修改参数
    #[RepeatSubmit]
    #[OperLog(title: '参数设置', businessType: BusinessType::UPDATE)]
    #[RequiresPermissions('system:config:edit')]
    public function update(Request $request): Response
    {
        $dto = self::bodyDto($request);
        $dto['configId'] = $request->post('configId');
        $dto['updateBy'] = self::userName($request->userId);
        ConfigService::addOrUpdate($dto);
        return Result::ok();
    }

    // 删除参数（逗号分隔 id）
    #[OperLog(title: '参数设置', businessType: BusinessType::DELETE)]
    #[RequiresPermissions('system:config:remove')]
    public function delete(Request $request, string $configIds): Response
    {
        ConfigService::delete(explode(',', $configIds));
        return Result::ok();
    }

    // 导出（与 list 同 DTO，从 body 取分页/过滤；@Keep -> 原始 xlsx 流）
    #[RepeatSubmit]
    #[OperLog(title: '参数设置', businessType: BusinessType::EXPORT)]
    #[RequiresPermissions('system:config:export')]
    public function export(Request $request): Response
    {
        $pageNum = (int) ($request->post('pageNum') ?: 1);
        $pageSize = (int) ($request->post('pageSize') ?: 0);
        $offset = ($pageNum - 1) * $pageSize;
        $result = ConfigService::list(self::bodyFilter($request), $offset, $pageSize);
        return ConfigExcel::export($result['rows']);
    }

    // 从 Redis 取操作人名（对齐 NestJS UserInfoPipe，admin:userName:token:{uid}）
    private static function userName($userId): string
    {
        return (string) (Redis::get(RedisKeys::adminName($userId)) ?? '');
    }

    // 新增/修改 body 白名单（仅业务字段，createBy/updateBy 由 controller 覆盖）
    // 校验对齐 NestJS 实体装饰器：configName/configKey/configValue/configType 均 @IsString（必填）
    private static function bodyDto(Request $request): array
    {
        foreach (['configName', 'configKey', 'configValue', 'configType'] as $field) {
            if (!is_string($request->post($field))) {
                throw new ApiException("$field 必须是字符串", 400);
            }
        }
        // 字段最大长度（超 DB 列长应 400 而非入库 500），对齐 NestJS @MaxLength
        if (mb_strlen((string) $request->post('configKey')) > 100) {
            throw new ApiException('configKey 长度不能超过 100', 400);
        }
        if (mb_strlen((string) $request->post('configValue')) > 500) {
            throw new ApiException('configValue 长度不能超过 500', 400);
        }
        // configType 枚举，对齐 NestJS @IsIn(['Y','N'])
        if (!in_array((string) $request->post('configType'), ['Y', 'N'], true)) {
            throw new ApiException('configType 只能是 Y 或 N', 400);
        }
        return [
            'configName' => (string) $request->post('configName'),
            'configKey' => (string) $request->post('configKey'),
            'configValue' => (string) $request->post('configValue'),
            'configType' => (string) $request->post('configType'),
            'remark' => is_string($request->post('remark')) ? $request->post('remark') : '',
        ];
    }

    // 列表过滤（query），含 params[beginTime]/params[endTime] 嵌套
    private static function queryFilter(Request $request): array
    {
        return [
            'configName' => $request->get('configName'),
            'configKey' => $request->get('configKey'),
            'configType' => $request->get('configType'),
            'params' => $request->get('params'),
        ];
    }

    // 导出过滤（body）
    private static function bodyFilter(Request $request): array
    {
        return [
            'configName' => $request->post('configName'),
            'configKey' => $request->post('configKey'),
            'configType' => $request->post('configType'),
            'params' => $request->post('params'),
        ];
    }
}
