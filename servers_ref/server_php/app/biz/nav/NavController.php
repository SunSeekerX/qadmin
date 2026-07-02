<?php

namespace app\biz\nav;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\PublicRoute;
use app\common\attributes\RequiresPermissions;

// 导航管理控制器（薄壳）：DTO 校验 + 调 Service。nav 控制器无任何权限/日志/防重提交装饰器
// 鉴权由全局 AuthMiddleware 处理；getNavData 公开（#[PublicRoute]），其余需 JWT
class NavController
{
    // GET /nav/data —— 公开，前端展示用导航树
    #[PublicRoute]
    public function getNavData(Request $request): Response
    {
        return Result::data(NavService::getFullNavData());
    }

    // ========== 分类 ==========

    // GET /nav/categories —— 分页（{rows,total} 装进 data）
    public function getCategoriesPaging(Request $request): Response
    {
        [$skip, $take] = self::paging($request);
        $result = NavService::getCategoriesPaging($skip, $take);
        return Result::data(['rows' => $result['rows'], 'total' => $result['total']]);
    }

    // GET /nav/categories/{id}
    public function getCategoryById(Request $request, $id): Response
    {
        return Result::data(NavService::getCategoryById(NavDto::parseInt($id)));
    }

    // POST /nav/categories
    #[RequiresPermissions('biz:nav:add')]
    public function createCategory(Request $request): Response
    {
        $dto = NavDto::createCategory(self::body($request));
        return Result::data(NavService::createCategory($dto));
    }

    // PUT /nav/categories/{id} —— body 经 NavDto::updateCategory 白名单，只取 name/sort/remark（对齐 NestJS UpdateCategoryDto）
    #[RequiresPermissions('biz:nav:edit')]
    public function updateCategory(Request $request, $id): Response
    {
        $dto = NavDto::updateCategory(self::body($request));
        return Result::data(NavService::updateCategory(NavDto::parseInt($id), $dto));
    }

    // DELETE /nav/categories/{id} —— FLAT 响应 {code,msg,success}
    #[RequiresPermissions('biz:nav:remove')]
    public function deleteCategory(Request $request, $id): Response
    {
        NavService::deleteCategory(NavDto::parseInt($id));
        return Result::raw(['success' => true]);
    }

    // DELETE /nav/categories —— body 为 CSV 字符串或 JSON 数组；FLAT 响应
    #[RequiresPermissions('biz:nav:remove')]
    public function bulkDeleteCategories(Request $request): Response
    {
        $ids = NavDto::parseIntArray(self::rawBody($request));
        NavService::deleteCategoryByIds($ids);
        return Result::raw(['success' => true]);
    }

    // ========== 网站 ==========

    // GET /nav/websites —— 全部网站
    public function getWebsites(Request $request): Response
    {
        return Result::data(NavService::getWebsites());
    }

    // GET /nav/websites/{id}
    public function getWebsiteById(Request $request, $id): Response
    {
        return Result::data(NavService::getWebsiteById(NavDto::parseInt($id)));
    }

    // GET /nav/categories/{categoryId}/websites
    public function getWebsitesByCategory(Request $request, $categoryId): Response
    {
        return Result::data(NavService::getWebsitesByCategory(NavDto::parseInt($categoryId)));
    }

    // GET /nav/categories/{categoryId}/websites/paging
    public function getWebsitesByCategoryPaging(Request $request, $categoryId): Response
    {
        [$skip, $take] = self::paging($request);
        $result = NavService::getWebsitesByCategoryPaging(NavDto::parseInt($categoryId), $skip, $take);
        return Result::data(['rows' => $result['rows'], 'total' => $result['total']]);
    }

    // POST /nav/websites
    #[RequiresPermissions('biz:nav:add')]
    public function createWebsite(Request $request): Response
    {
        $dto = NavDto::createWebsite(self::body($request));
        return Result::data(NavService::createWebsite($dto));
    }

    // PUT /nav/websites/{id}
    #[RequiresPermissions('biz:nav:edit')]
    public function updateWebsite(Request $request, $id): Response
    {
        $dto = NavDto::updateWebsite(self::body($request));
        return Result::data(NavService::updateWebsite(NavDto::parseInt($id), $dto));
    }

    // DELETE /nav/websites/{id} —— FLAT 响应
    #[RequiresPermissions('biz:nav:remove')]
    public function deleteWebsite(Request $request, $id): Response
    {
        NavService::deleteWebsiteById(NavDto::parseInt($id));
        return Result::raw(['success' => true]);
    }

    // DELETE /nav/websites —— body CSV 或 JSON 数组；FLAT 响应
    #[RequiresPermissions('biz:nav:remove')]
    public function bulkDeleteWebsites(Request $request): Response
    {
        $ids = NavDto::parseIntArray(self::rawBody($request));
        NavService::deleteWebsiteByIds($ids);
        return Result::raw(['success' => true]);
    }

    // PUT /nav/{type}/{id}/sort —— body {sort:int}；type=categories->category，其余->website；FLAT 响应
    #[RequiresPermissions('biz:nav:edit')]
    public function updateSort(Request $request, $type, $id): Response
    {
        $body = self::body($request);
        $sort = NavDto::parseInt($body['sort'] ?? null);
        NavService::updateSort($type === 'categories' ? 'category' : 'website', NavDto::parseInt($id), $sort);
        return Result::raw(['success' => true]);
    }

    // GET /nav/check-url?url= —— DataObj 包裹 {success:bool}
    public function checkUrl(Request $request): Response
    {
        $url = (string) ($request->get('url') ?? '');
        return Result::data(['success' => NavService::checkUrl($url)]);
    }

    // GET /nav/favicon?url= —— 对齐 NestJS：DataObj 包裹字符串，响应 {code,msg,data:"<url>"}
    public function getFavicon(Request $request): Response
    {
        $url = (string) ($request->get('url') ?? '');
        return Result::data(NavService::getFavicon($url));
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

    // 原始 body：批量删除支持 CSV 字符串或 JSON 数组，需保留原始类型不强转为对象
    private static function rawBody(Request $request)
    {
        $raw = $request->rawBody();
        $decoded = json_decode($raw, true);
        // JSON 数组直接返回；否则按裸字符串（CSV）处理
        return is_array($decoded) ? $decoded : $raw;
    }
}
