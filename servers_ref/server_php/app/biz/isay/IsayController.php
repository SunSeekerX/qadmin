<?php

namespace app\biz\isay;

use support\Response;
use support\Redis;
use app\common\Request;
use app\common\Result;
use app\common\RedisKeys;
use app\common\attributes\PublicRoute;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\RequiresPermissions;

// 随言（微语）控制器（薄壳）：DTO 校验 + 调 Service。对齐 server/src/modules_biz/isay/isay.controller.ts
// 鉴权由全局 AuthMiddleware 处理；publicList 公开（#[PublicRoute]），其余需 JWT + 权限
// 分页响应经 NestJS 通用 transform interceptor 包成 {code,msg,data:{rows,total}}（嵌套），与 nav 一致，故用 Result::data
class IsayController
{
    // POST /isay —— 新增（createBy/updateBy = 当前用户名）
    #[RepeatSubmit]
    #[RequiresPermissions('biz:isay:add')]
    public function add(Request $request): Response
    {
        $dto = IsayDto::add(self::body($request));
        IsayService::add($dto, self::userName($request->userId));
        return Result::ok();
    }

    // GET /isay/public —— 公开列表（免登录，status='0'，仅 id/content/createTime，分页，keyword 模糊）
    #[PublicRoute]
    public function publicList(Request $request): Response
    {
        [$skip, $take] = self::paging($request);
        $keyword = $request->get('keyword');
        $result = IsayService::publicList($keyword !== null ? (string) $keyword : null, $skip, $take);
        return Result::data(['rows' => $result['rows'], 'total' => $result['total']]);
    }

    // GET /isay/list —— 后台分页（status/keyword 过滤，createTime DESC）
    #[RequiresPermissions('biz:isay:query')]
    public function list(Request $request): Response
    {
        [$skip, $take] = self::paging($request);
        $status = $request->get('status');
        $keyword = $request->get('keyword');
        $result = IsayService::list(
            $status !== null ? (string) $status : null,
            $keyword !== null ? (string) $keyword : null,
            $skip,
            $take,
        );
        return Result::data(['rows' => $result['rows'], 'total' => $result['total']]);
    }

    // GET /isay/{id} —— 详情（未找到 data:null）
    #[RequiresPermissions('biz:isay:query')]
    public function one(Request $request, $id): Response
    {
        return Result::data(IsayService::findById(IsayDto::parseInt($id)));
    }

    // PUT /isay —— 更新（updateBy = 当前用户名，只改 content/status）
    #[RepeatSubmit]
    #[RequiresPermissions('biz:isay:edit')]
    public function update(Request $request): Response
    {
        $dto = IsayDto::update(self::body($request));
        IsayService::update($dto, self::userName($request->userId));
        return Result::ok();
    }

    // DELETE /isay/{ids} —— 批量删除（逗号分隔）
    #[RequiresPermissions('biz:isay:remove')]
    public function delete(Request $request, string $ids): Response
    {
        IsayService::delete(IsayDto::parseIntArray($ids));
        return Result::ok();
    }

    // PaginationPipe：take = pageSize ?? 0；skip = pageNum ? (pageNum-1)*pageSize : 0
    private static function paging(Request $request): array
    {
        $pageNum = $request->get('pageNum');
        $pageSize = $request->get('pageSize');
        $take = is_numeric($pageSize) ? (int) $pageSize : 0;
        $skip = is_numeric($pageNum) ? ((int) $pageNum - 1) * $take : 0;
        return [$skip, $take];
    }

    // @Body JSON 体（对象）
    private static function body(Request $request): array
    {
        $body = json_decode($request->rawBody(), true);
        return is_array($body) ? $body : [];
    }

    // 从 Redis 取操作人名（对齐 NestJS UserInfoPipe，qadmin:admin:name:{uid}）
    private static function userName($userId): string
    {
        return (string) (Redis::get(RedisKeys::adminName($userId)) ?? '');
    }
}
