<?php

namespace app\modules\system\menu;

use support\Response;
use support\Redis;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\RedisKeys;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\RequiresPermissions;

// 菜单管理控制器（薄壳）。属性镜像 NestJS 装饰器
// treeselect / list/exclude / roleMenuTreeselect 按各自调用场景的权限放行（对齐 NestJS）
class MenuController
{
    // 新增菜单
    #[RepeatSubmit]
    #[RequiresPermissions('system:menu:add')]
    public function add(Request $request): Response
    {
        $dto = self::body($request);
        $userName = self::userName($request);
        $dto['createBy'] = $dto['updateBy'] = $userName;
        MenuService::addOrUpdate($dto);
        return Result::ok();
    }

    // 菜单列表（扁平，前端建树）
    #[RequiresPermissions('system:menu:query')]
    public function list(Request $request): Response
    {
        return Result::data(MenuService::list((string) $request->get('menuName', ''), (string) $request->get('status', '')));
    }

    // 查询菜单树结构
    // 被角色分配菜单、租户套餐选菜单对话框调用，按这些场景的权限放行
    #[RequiresPermissions(['system:menu:query', 'system:role:query', 'system:tenant:add', 'system:tenant:edit'])]
    public function treeselect(Request $request): Response
    {
        return Result::data(MenuService::treeselect());
    }

    // 通过 id 查询单条详情
    #[RequiresPermissions('system:menu:query')]
    public function one(Request $request, $menuId): Response
    {
        return Result::data(MenuService::findRawById((int) $menuId));
    }

    // 查询除自己(包括子类)外的菜单列表
    #[RequiresPermissions('system:menu:query')]
    public function outList(Request $request, $menuId): Response
    {
        return Result::data(MenuService::outList((int) $menuId));
    }

    // 修改菜单
    #[RepeatSubmit]
    #[RequiresPermissions('system:menu:edit')]
    public function update(Request $request): Response
    {
        $dto = self::body($request);
        $dto['updateBy'] = self::userName($request);
        MenuService::addOrUpdate($dto);
        return Result::ok();
    }

    // 删除菜单（有子菜单则拒绝）
    #[RequiresPermissions('system:menu:remove')]
    public function delete(Request $request, $menuId): Response
    {
        $menuId = (int) $menuId;
        if (MenuService::findChildsByParentId($menuId)) {
            throw new ApiException('该菜单下还存在其他菜单，无法删除');
        }
        MenuService::delete($menuId);
        return Result::ok();
    }

    // 通过角色 id 查询该角色的菜单权限。menus/checkedKeys 摊平到顶层（对齐 NestJS 返回 plain object）
    // 仅被角色管理的分配菜单对话框调用，按 role:query 或 menu:query 放行
    #[RequiresPermissions(['system:role:query', 'system:menu:query'])]
    public function roleMenuTreeselect(Request $request, $roleId): Response
    {
        $menus = MenuService::treeselect();
        $checkedKeys = MenuService::getCheckedKeys((int) $roleId);
        return Result::raw(['menus' => $menus, 'checkedKeys' => $checkedKeys]);
    }

    // 取请求体 JSON（对齐 NestJS @Body）
    // 校验对齐 NestJS 实体/AddDto：menuName/menuType @IsString，orderNum/parentId @IsNumber（必填）
    private static function body(Request $request): array
    {
        $body = json_decode($request->rawBody(), true);
        $body = is_array($body) ? $body : [];
        foreach (['menuName', 'menuType'] as $field) {
            if (!is_string($body[$field] ?? null)) {
                throw new ApiException("$field 必须是字符串", 400);
            }
        }
        foreach (['orderNum', 'parentId'] as $field) {
            if (!is_int($body[$field] ?? null) && !is_float($body[$field] ?? null)) {
                throw new ApiException("$field 必须是数字", 400);
            }
        }
        return $body;
    }

    // createBy/updateBy 用：从 Redis 取用户名（对齐 NestJS @User(userName, UserInfoPipe)）
    private static function userName(Request $request): string
    {
        return (string) (Redis::get(RedisKeys::adminName($request->userId)) ?? '');
    }
}
