<?php

namespace app\common;

use support\Request;

// 分页参数，对齐 NestJS PaginationDto + PaginationPipe
class Pagination
{
    public int $pageNum;
    public int $pageSize;
    public int $offset;
    public ?string $orderByColumn;
    public ?string $isAsc;

    public static function of(Request $request): self
    {
        $p = new self();
        $p->pageNum = max(1, (int) ($request->get('pageNum') ?: 1));
        $p->pageSize = (int) ($request->get('pageSize') ?: 10);
        $p->offset = ($p->pageNum - 1) * $p->pageSize;
        $p->orderByColumn = $request->get('orderByColumn') ?: null;
        $p->isAsc = $request->get('isAsc') ?: null;
        return $p;
    }

    // 把排序参数转成安全的 [列, 方向]，列名做白名单防注入由调用方校验
    public function order(): ?array
    {
        if (!$this->orderByColumn) {
            return null;
        }
        $dir = ($this->isAsc === 'desc' || $this->isAsc === 'descending') ? 'desc' : 'asc';
        return [$this->orderByColumn, $dir];
    }
}
