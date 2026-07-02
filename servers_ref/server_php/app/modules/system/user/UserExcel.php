<?php

namespace app\modules\system\user;

use support\Response;
use app\common\ApiException;

use PhpOffice\PhpSpreadsheet\Spreadsheet;
use PhpOffice\PhpSpreadsheet\IOFactory;
use PhpOffice\PhpSpreadsheet\Writer\Xlsx;

// 用户 xlsx 导出/模板/解析。列头/键必须与 NestJS @Excel 装饰器一致（导入校验靠表头比对）
// xlsx 二进制无需跨端字节一致，仅列头/键需匹配以保证 round-trip 导入
class UserExcel
{
    // 导出列（EXPORT/ALL，按 sort 顺序）：propertyKey => 中文表头
    private const EXPORT_COLUMNS = [
        'userId' => '用户Id',
        'userName' => '用户账号',
        'nickName' => '用户昵称',
        'phonenumber' => '手机号码',
        'status' => '帐号状态',
        'createTime' => '创建时间',
        'createBy' => '创建人',
        'remark' => '备注',
    ];

    // 导入模板表头：第 0 行 propertyKey（解析键 + 校验头），第 1 行人类标签
    private const IMPORT_KEYS = ['userName', 'nickName', 'phonenumber', 'password', 'status'];
    private const IMPORT_LABELS = ['用户账号', '用户昵称', '手机号码', '密码', '帐号状态'];

    private const SHEET_NAME = '表格1';

    // 导出：rows 为 list() 序列化后的用户数组
    public static function export(array $rows): Response
    {
        self::ensureLib();
        $spreadsheet = new Spreadsheet();
        $sheet = $spreadsheet->getActiveSheet();
        $sheet->setTitle(self::SHEET_NAME);

        $col = 1;
        foreach (self::EXPORT_COLUMNS as $label) {
            $sheet->setCellValue([$col, 1], $label);
            $col++;
        }
        $rowIdx = 2;
        foreach ($rows as $r) {
            $col = 1;
            foreach (array_keys(self::EXPORT_COLUMNS) as $key) {
                $sheet->setCellValueExplicit([$col, $rowIdx], (string) ($r[$key] ?? ''), \PhpOffice\PhpSpreadsheet\Cell\DataType::TYPE_STRING);
                $col++;
            }
            $rowIdx++;
        }
        return self::stream($spreadsheet, 'user_export.xlsx');
    }

    // 导入模板：两行表头（propertyKey + 标签）
    public static function template(): Response
    {
        self::ensureLib();
        $spreadsheet = new Spreadsheet();
        $sheet = $spreadsheet->getActiveSheet();
        $sheet->setTitle(self::SHEET_NAME);
        $col = 1;
        foreach (self::IMPORT_KEYS as $i => $key) {
            $sheet->setCellValue([$col, 1], $key);
            $sheet->setCellValue([$col, 2], self::IMPORT_LABELS[$i]);
            $col++;
        }
        return self::stream($spreadsheet, 'user_import_template.xlsx');
    }

    // 解析导入文件：校验第 0 行表头，从第 2 行起读数据，obj[propertyKey] = cell
    public static function parse(string $path): array
    {
        self::ensureLib();
        $spreadsheet = IOFactory::load($path);
        $sheet = $spreadsheet->getActiveSheet();
        $data = $sheet->toArray(null, true, true, false);
        if (count($data) < 2) {
            throw new ApiException('文件格式错误');
        }
        $header = array_map(fn ($v) => (string) $v, array_slice($data[0], 0, count(self::IMPORT_KEYS)));
        if ($header !== self::IMPORT_KEYS) {
            throw new ApiException('文件格式错误');
        }
        $out = [];
        foreach (array_slice($data, 2) as $cells) {
            $obj = [];
            foreach (self::IMPORT_KEYS as $i => $key) {
                $obj[$key] = isset($cells[$i]) && $cells[$i] !== null ? (string) $cells[$i] : '';
            }
            $out[] = $obj;
        }
        return $out;
    }

    // 把 spreadsheet 写成 xlsx 二进制流，attachment 下载
    private static function stream(Spreadsheet $spreadsheet, string $fileName): Response
    {
        $writer = new Xlsx($spreadsheet);
        ob_start();
        $writer->save('php://output');
        $content = ob_get_clean();
        $spreadsheet->disconnectWorksheets();
        return new Response(200, [
            'Content-Type' => 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',
            'Content-Disposition' => 'attachment; filename=' . $fileName,
        ], $content);
    }

    private static function ensureLib(): void
    {
        if (!class_exists(Spreadsheet::class)) {
            throw new ApiException('xlsx 组件未安装：请 composer require phpoffice/phpspreadsheet');
        }
    }
}
