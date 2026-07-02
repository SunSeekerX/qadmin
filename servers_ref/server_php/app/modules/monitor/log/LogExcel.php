<?php

namespace app\modules\monitor\log;

use support\Response;
use PhpOffice\PhpSpreadsheet\Spreadsheet;
use PhpOffice\PhpSpreadsheet\Writer\Xlsx;
use app\modules\system\dict\DictService;

// 日志导出（对齐 NestJS @Excel 列集/顺序/标签/字典映射）。@Keep -> 原始 xlsx 流，无 code/msg 包裹
// businessType 走 sys_oper_type，status 走 sys_common_status；oper_time/login_time 格式化为 YYYY-MM-DD HH:mm:ss
class LogExcel
{
    // 操作日志列：[字段, 标签, 字典类型(可选)]，仅含 @Excel 注解字段，顺序按属性声明序
    private const OPER_COLUMNS = [
        ['title', '模块标题', null],
        ['businessType', '业务类型', 'sys_oper_type'],
        ['method', '方法名称', null],
        ['requestMethod', '请求方式', null],
        ['operName', '操作人员', null],
        ['operUrl', '请求URL', null],
        ['operIp', '主机地址', null],
        ['operLocation', '操作地点', null],
        ['status', '操作状态', 'sys_common_status'],
        ['operTime', '操作时间', null],
    ];

    // 登录日志列：msg 标签 NestJS 源码即为 '登录状态'（bug-for-bug 复刻）
    private const LOGININFOR_COLUMNS = [
        ['userName', '用户账号', null],
        ['ipaddr', '登录IP地址', null],
        ['loginLocation', '登录地点', null],
        ['browser', '浏览器类型', null],
        ['os', '浏览器操作系统类型', null],
        ['status', '登录状态', 'sys_common_status'],
        ['msg', '登录状态', null],
        ['loginTime', '操作时间', null],
    ];

    private const DATE_FIELDS = ['operTime', 'loginTime'];

    // 导出操作日志
    public static function exportOper(array $rows): Response
    {
        return self::write(self::OPER_COLUMNS, $rows, 'oper_log.xlsx');
    }

    // 导出登录日志
    public static function exportLogininfor(array $rows): Response
    {
        return self::write(self::LOGININFOR_COLUMNS, $rows, 'logininfor.xlsx');
    }

    // 写 xlsx：字典列做 value->label 映射，时间列格式化，其余原值
    private static function write(array $columns, array $rows, string $filename): Response
    {
        $dictMaps = [];
        $book = new Spreadsheet();
        $sheet = $book->getActiveSheet();
        $col = 1;
        foreach ($columns as [$field, $label, $dictType]) {
            $sheet->setCellValue([$col++, 1], $label);
        }
        $rowIdx = 2;
        foreach ($rows as $row) {
            $col = 1;
            foreach ($columns as [$field, $label, $dictType]) {
                $value = $row[$field] ?? '';
                if ($dictType) {
                    $dictMaps[$dictType] ??= self::dictMap($dictType);
                    $value = $dictMaps[$dictType][(string) $value] ?? $value;
                } elseif (in_array($field, self::DATE_FIELDS, true)) {
                    $value = self::fmtDate($value);
                }
                $sheet->setCellValue([$col++, $rowIdx], (string) $value);
            }
            $rowIdx++;
        }
        $tmp = tempnam(sys_get_temp_dir(), 'log_xlsx_');
        (new Xlsx($book))->save($tmp);
        $body = file_get_contents($tmp);
        unlink($tmp);
        return new Response(200, [
            'Content-Type' => 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',
            'Content-Disposition' => 'attachment; filename="' . $filename . '"',
        ], $body);
    }

    // 字典 dictValue -> dictLabel 映射
    private static function dictMap(string $dictType): array
    {
        $map = [];
        foreach (DictService::getDictDataByDictType($dictType) as $item) {
            $map[(string) $item['dictValue']] = $item['dictLabel'];
        }
        return $map;
    }

    // UTC 时间（DB datetime 或 ISO 8601）-> 业务时区 YYYY-MM-DD HH:mm:ss（导出用）
    private static function fmtDate($value): string
    {
        if (!$value) {
            return '';
        }
        $s = (string) $value;
        // ISO 8601 带 Z 或 ±偏移的已含时区信息，strtotime 直接解析；裸 datetime 补 ' UTC' 防进程时区二次偏移
        $hasTimezone = str_ends_with($s, 'Z') || preg_match('/[+-]\d{2}:\d{2}$/', $s);
        $ts = strtotime($hasTimezone ? $s : $s . ' UTC');
        // 进程恒 UTC，显示须显式转业务时区（用 formatBizTime，与 JobExcel 等口径一致）
        return $ts === false ? $s : \app\common\Env::formatBizTime($ts);
    }
}
