<?php

namespace app\modules\system\config;

use support\Response;
use PhpOffice\PhpSpreadsheet\Spreadsheet;
use PhpOffice\PhpSpreadsheet\Writer\Xlsx;

// 参数设置导出（对齐 NestJS @Excel 列集/顺序/标签）。@Keep -> 原始 xlsx 流，无 code/msg 包裹
// 列序：实体字段声明序（sort 0）在前，BaseEntity 导出字段按 sort 100/101/102 在后
class ConfigExcel
{
    // 列定义：[字段, 标签]，configType 走 sys_yes_no 字典映射
    private const COLUMNS = [
        ['configId', '参数主键'],
        ['configName', '参数名称'],
        ['configKey', '参数键名'],
        ['configValue', '参数键值'],
        ['configType', '系统内置'],
        ['createTime', '创建时间'],
        ['createBy', '创建人'],
        ['remark', '备注'],
    ];

    public static function export(array $rows): Response
    {
        $book = new Spreadsheet();
        $sheet = $book->getActiveSheet();
        $col = 1;
        foreach (self::COLUMNS as [$field, $label]) {
            $sheet->setCellValue([$col++, 1], $label);
        }
        $rowIdx = 2;
        foreach ($rows as $row) {
            $col = 1;
            foreach (self::COLUMNS as [$field, $label]) {
                $value = $row[$field] ?? '';
                if ($field === 'configType') {
                    $value = $value === 'Y' ? '是' : '否';
                }
                $sheet->setCellValue([$col++, $rowIdx], (string) $value);
            }
            $rowIdx++;
        }
        $tmp = tempnam(sys_get_temp_dir(), 'config_xlsx_');
        (new Xlsx($book))->save($tmp);
        $body = file_get_contents($tmp);
        unlink($tmp);
        return new Response(200, [
            'Content-Type' => 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',
            'Content-Disposition' => 'attachment; filename="config.xlsx"',
        ], $body);
    }
}
