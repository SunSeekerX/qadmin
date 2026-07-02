<?php

namespace app\modules\system\dept;

use support\Db;
use app\common\ApiException;
use app\common\Tree;
use app\modules\system\tenant\TenantClause;

// 部门服务：逐行对齐 server NestJS dept.service.ts，表名无前缀 dept，自关联列 parent_dept_id（字面 camelCase）
// 物化路径 mpath 由代码显式维护（NestJS 靠 TypeORM @Tree('materialized-path')，此处复刻 Go 事务逻辑）
// 隔离表：读写经 TenantClause 加 tenant_id 过滤/落库（TENANT_ENABLE=false 时全部 no-op，seed 库无该列）
class DeptService
{
    // 新增/编辑：parentId 真值则带出父部门；有 deptId 走更新，否则走新增
    public static function addOrUpdate(array $dto): void
    {
        $deptId = isset($dto['deptId']) ? (int) $dto['deptId'] : 0;
        if ($deptId) {
            self::update($dto, $deptId);
        } else {
            self::add($dto);
        }
    }

    // 新增：INSERT 后算 mpath 再 UPDATE，事务包裹（root: "<id>."，子: "<父mpath><id>."）
    private static function add(array $dto): void
    {
        $parentId = (int) ($dto['parentId'] ?? 0);
        $now = gmdate('Y-m-d H:i:s');
        Db::transaction(function () use ($dto, $parentId, $now) {
            $deptId = Db::table('sys_dept')->insertGetId(TenantClause::stamp([
                'dept_name' => (string) ($dto['deptName'] ?? ''),
                'order_num' => (int) ($dto['orderNum'] ?? 0),
                'leader' => $dto['leader'] ?? null,
                'phone' => $dto['phone'] ?? null,
                'email' => $dto['email'] ?? null,
                'status' => (string) ($dto['status'] ?? '0'),
                'remark' => (string) ($dto['remark'] ?? ''),
                'create_by' => (string) ($dto['createBy'] ?? ''),
                'update_by' => (string) ($dto['updateBy'] ?? ''),
                'parent_dept_id' => $parentId ?: null,
                'del_flag' => '0',
                'create_time' => $now,
                'update_time' => $now,
            ]));
            $parentMpath = '';
            if ($parentId) {
                $pq = Db::table('sys_dept')->where('dept_id', $parentId);
                TenantClause::apply($pq);
                $p = $pq->first();
                $parentMpath = $p ? (string) ($p->mpath ?? '') : '';
            }
            $mpath = $parentMpath . $deptId . '.';
            $mq = Db::table('sys_dept')->where('dept_id', $deptId);
            TenantClause::apply($mq);
            $mq->update(['mpath' => $mpath]);
        });
    }

    // 更新：校验存在 -> UPDATE 字段 -> mpath 变化时改自身并 REPLACE 级联子孙，事务包裹
    private static function update(array $dto, int $deptId): void
    {
        $exist = self::findById($deptId);
        if (!$exist) {
            throw new ApiException('部门不存在或不属于当前租户');
        }
        $parentId = (int) ($dto['parentId'] ?? 0);
        $now = gmdate('Y-m-d H:i:s');
        Db::transaction(function () use ($dto, $deptId, $parentId, $exist, $now) {
            $oldMpath = (string) ($exist->mpath ?? '');
            $parentMpath = '';
            if ($parentId) {
                $pq = Db::table('sys_dept')->where('dept_id', $parentId);
                TenantClause::apply($pq);
                $p = $pq->first();
                $parentMpath = $p ? (string) ($p->mpath ?? '') : '';
            }
            // 不能挂到自身或子部门下
            if ($parentId && str_contains('.' . $parentMpath, '.' . $deptId . '.')) {
                throw new ApiException('不能将部门挂载到自身或其子部门下');
            }
            $upd = Db::table('sys_dept')->where('dept_id', $deptId);
            TenantClause::apply($upd);
            $upd->update([
                'dept_name' => (string) ($dto['deptName'] ?? ''),
                'parent_dept_id' => $parentId ?: null,
                'order_num' => (int) ($dto['orderNum'] ?? 0),
                'leader' => $dto['leader'] ?? null,
                'phone' => $dto['phone'] ?? null,
                'email' => $dto['email'] ?? null,
                'status' => (string) ($dto['status'] ?? '0'),
                'remark' => (string) ($dto['remark'] ?? ''),
                'update_by' => (string) ($dto['updateBy'] ?? ''),
                'update_time' => $now,
            ]);
            $newMpath = $parentMpath . $deptId . '.';
            if ($oldMpath !== $newMpath) {
                $mp = Db::table('sys_dept')->where('dept_id', $deptId);
                TenantClause::apply($mp);
                $mp->update(['mpath' => $newMpath]);
                if ($oldMpath !== '') {
                    $casc = Db::table('sys_dept')
                        ->where('mpath', 'like', $oldMpath . '%')
                        ->where('dept_id', '!=', $deptId);
                    TenantClause::apply($casc);
                    $casc->update(['mpath' => Db::raw("REPLACE(mpath, " . self::quote($oldMpath) . ", " . self::quote($newMpath) . ")")]);
                }
            }
        });
    }

    // 查询部门列表（原始别名，含 ifnull(parent_dept_id,0)），按 orderNum、createTime 升序
    public static function list(?string $deptName, ?string $status): array
    {
        $q = Db::table('sys_dept as dept')
            ->where('dept.del_flag', '0');
        TenantClause::apply($q, 'dept');
        if ($deptName !== null && $deptName !== '') {
            $q->where('dept.dept_name', 'like', '%' . $deptName . '%');
        }
        if ($status !== null && $status !== '') {
            $q->where('dept.status', $status);
        }
        $rows = $q->selectRaw('dept.dept_id AS deptId, dept.create_time AS createTime, dept.dept_name AS deptName, dept.order_num AS orderNum, dept.status AS status, ifnull(dept.`parent_dept_id`,0) AS parentId')
            ->orderBy('dept.order_num', 'asc')
            ->orderBy('dept.create_time', 'asc')
            ->get();
        return self::rows($rows);
    }

    // 通过 id 查询整行（用于校验存在）
    public static function findById(int $deptId): ?object
    {
        $q = Db::table('sys_dept')->where('dept_id', $deptId);
        TenantClause::apply($q);
        return $q->first();
    }

    // 通过 id 查询返回前端原始结构，无则 null
    public static function findRawById(int $deptId): ?array
    {
        $q = Db::table('sys_dept as dept')
            ->where('dept.del_flag', '0')
            ->where('dept.dept_id', $deptId);
        TenantClause::apply($q, 'dept');
        $row = $q
            ->selectRaw('dept.dept_id AS deptId, dept.create_time AS createTime, dept.dept_name AS deptName, dept.order_num AS orderNum, dept.status AS status, dept.leader AS leader, dept.phone AS phone, dept.email AS email, ifnull(dept.`parent_dept_id`,0) AS parentId')
            ->first();
        return $row ? (array) $row : null;
    }

    // 查询除自己(含子树)外的所有部门：mpath 前补 '.' 后不含 '.<id>.'
    public static function outList(int $deptId): array
    {
        $q = Db::table('sys_dept as dept')
            ->where('dept.del_flag', '0')
            ->whereRaw("concat('.',dept.mpath) not like ?", ['%.' . $deptId . '.%']);
        TenantClause::apply($q, 'dept');
        $rows = $q
            ->selectRaw('dept.dept_id AS deptId, dept.create_time AS createTime, dept.dept_name AS deptName, dept.order_num AS orderNum, dept.status AS status, ifnull(dept.`parent_dept_id`,0) AS parentId')
            ->get();
        return self::rows($rows);
    }

    // 通过 parentId 查直接子部门（删除前校验用）
    public static function findChildsByParentId(int $parentId): array
    {
        $q = Db::table('sys_dept as dept')
            ->where('dept.del_flag', '0')
            ->where('dept.parent_dept_id', $parentId);
        TenantClause::apply($q, 'dept');
        return $q->get()->all();
    }

    // 软删除：置 del_flag、update_by、update_time（时间由代码显式控制，对齐 NestJS）
    public static function delete(int $deptId, string $userName): void
    {
        $q = Db::table('sys_dept')->where('dept_id', $deptId);
        TenantClause::apply($q);
        $q->update([
            'del_flag' => '2',
            'update_by' => $userName,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 部门树（按数据权限）：内连 user(create_by=user_name)，dataScope 片段为空则不加
    public static function treeselectByOrg(?string $dataScopeSql): array
    {
        $q = Db::table('sys_dept as dept')
            ->join('sys_user as user', 'dept.create_by', '=', 'user.user_name')
            ->where('dept.del_flag', '0');
        TenantClause::apply($q, 'dept');
        if ($dataScopeSql) {
            $q->whereRaw($dataScopeSql);
        }
        $rows = $q->selectRaw('dept.dept_id AS id, dept.dept_name AS label, dept.`parent_dept_id` AS parentId')->get();
        return Tree::handle(self::rows($rows));
    }

    // 部门树（无连表、无数据权限）：roleDeptTreeselect 用
    public static function treeselect(): array
    {
        $q = Db::table('sys_dept as dept')
            ->where('dept.del_flag', '0');
        TenantClause::apply($q, 'dept');
        $rows = $q
            ->selectRaw('dept.dept_id AS id, dept.dept_name AS label, dept.`parent_dept_id` AS parentId')
            ->get();
        return Tree::handle(self::rows($rows));
    }

    // 角色已授权的部门 id 数组：连 sys_role_dept + role，过滤 role.del_flag
    public static function getCheckedKeys(int $roleId): array
    {
        $q = Db::table('sys_dept as dept')
            ->join('sys_role_dept', 'sys_role_dept.dept_id', '=', 'dept.dept_id')
            ->join('sys_role as role', 'role.role_id', '=', 'sys_role_dept.role_id')
            ->where('sys_role_dept.role_id', $roleId)
            ->where('dept.del_flag', '0')
            ->where('role.del_flag', '0');
        TenantClause::apply($q, 'dept');
        $rows = $q->pluck('dept.dept_id')->all();
        return array_map('intval', $rows);
    }

    // collection -> 关联数组列表，统一整型化 id 字段
    private static function rows($rows): array
    {
        return array_map(function ($r) {
            $a = (array) $r;
            if (isset($a['deptId'])) {
                $a['deptId'] = (int) $a['deptId'];
            }
            if (isset($a['orderNum'])) {
                $a['orderNum'] = (int) $a['orderNum'];
            }
            if (isset($a['parentId']) && $a['parentId'] !== null) {
                $a['parentId'] = (int) $a['parentId'];
            }
            if (isset($a['id'])) {
                $a['id'] = (int) $a['id'];
            }
            return $a;
        }, $rows->all());
    }

    // REPLACE 字面量转义（仅用于内部 mpath，值来源是 DB 自身的点分路径，无用户输入）
    private static function quote(string $s): string
    {
        return "'" . str_replace("'", "''", $s) . "'";
    }
}
