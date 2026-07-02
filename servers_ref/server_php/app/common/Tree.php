<?php

namespace app\common;

// 构造树形结构，对齐 NestJS SharedService.handleTree
class Tree
{
    // $data 为关联数组列表；父节点不存在的视为根
    public static function handle(array $data, string $id = 'id', string $parentId = 'parentId', string $children = 'children'): array
    {
        $nodeIds = [];
        foreach ($data as $d) {
            $nodeIds[$d[$id]] = true;
        }
        $byParent = [];
        foreach ($data as $d) {
            $byParent[$d[$parentId] ?? ''][] = $d;
        }
        $build = function ($pid) use (&$build, $byParent, $id, $children) {
            $nodes = $byParent[$pid] ?? [];
            foreach ($nodes as &$n) {
                $kids = $build($n[$id]);
                if ($kids) {
                    $n[$children] = $kids;
                }
            }
            unset($n);
            return $nodes;
        };
        $roots = [];
        foreach ($data as $d) {
            $p = $d[$parentId] ?? '';
            if (!isset($nodeIds[$p])) {
                $kids = $build($d[$id]);
                if ($kids) {
                    $d[$children] = $kids;
                }
                $roots[] = $d;
            }
        }
        return $roots;
    }
}
