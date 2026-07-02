<?php

namespace app\modules\system\dict;

use support\Response;
use PhpOffice\PhpSpreadsheet\Spreadsheet;
use PhpOffice\PhpSpreadsheet\Writer\Xlsx;

// 字典导出（对齐 NestJS @Excel 列集/顺序/标签）。@Keep -> 原始 xlsx 流，无 code/msg 包裹
// status 列走 sys_normal_disable 字典映射（与 NestJS ExcelService 一致，Go 导原始 0/1 不采纳）
class DictExcel
{
    // 字典类型列：[字段, 标签]
    private const TYPE_COLUMNS = [
        ['dictId', '字典编码'],
        ['dictName', '字典名称'],
        ['dictType', '字典类型'],
        ['status', '状态'],
        ['remark', '备注'],
        ['createTime', '创建时间'],
        ['createBy', '创建人'],
    ];

    // 字典数据列：[字段, 标签]
    private const DATA_COLUMNS = [
        ['dictCode', '字典编码'],
        ['dictSort', '字典排序'],
        ['dictLabel', '字典标签'],
        ['dictValue', '字典键值'],
        ['cssClass', '样式属性（其他样式扩展）'],
        ['listClass', '表格回显样式'],
        ['status', '状态'],
        ['remark', '备注'],
        ['createTime', '创建时间'],
        ['createBy', '创建人'],
    ];

    // 导出字典类型
    public static function exportType(array $rows): Response
    {
        return self::write(self::TYPE_COLUMNS, $rows, 'dict_type.xlsx');
    }

    // 导出字典数据
    public static function exportData(array $rows): Response
    {
        return self::write(self::DATA_COLUMNS, $rows, 'dict_data.xlsx');
    }

    // 写 xlsx：status 列做字典标签映射，其余原值
    private static function write(array $columns, array $rows, string $filename): Response
    {
        $statusMap = self::statusLabelMap();
        $book = new Spreadsheet();
        $sheet = $book->getActiveSheet();
        $col = 1;
        foreach ($columns as [$field, $label]) {
            $sheet->setCellValue([$col++, 1], $label);
        }
        $rowIdx = 2;
        foreach ($rows as $row) {
            $col = 1;
            foreach ($columns as [$field, $label]) {
                $value = $row[$field] ?? '';
                if ($field === 'status') {
                    $value = $statusMap[(string) $value] ?? $value;
                }
                $sheet->setCellValue([$col++, $rowIdx], (string) $value);
            }
            $rowIdx++;
        }
        $tmp = tempnam(sys_get_temp_dir(), 'dict_xlsx_');
        (new Xlsx($book))->save($tmp);
        $body = file_get_contents($tmp);
        unlink($tmp);
        return new Response(200, [
            'Content-Type' => 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',
            'Content-Disposition' => 'attachment; filename="' . $filename . '"',
        ], $body);
    }

    // sys_normal_disable 字典：dictValue -> dictLabel（0=正常 1=停用）
    private static function statusLabelMap(): array
    {
        $map = [];
        foreach (DictService::getDictDataByDictType('sys_normal_disable') as $item) {
            $map[(string) $item['dictValue']] = $item['dictLabel'];
        }
        return $map;
    }
}
