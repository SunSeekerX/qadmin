<?php

namespace app\modules\monitor\job;

use support\Response;
use app\common\ApiException;
use PhpOffice\PhpSpreadsheet\Spreadsheet;
use PhpOffice\PhpSpreadsheet\Writer\Xlsx;

// 定时任务 / 日志 xlsx 导出（phpoffice/phpspreadsheet 2.x，array-coord API），对齐其它模块导出形态
class JobExcel
{
    public static function exportJobs(array $rows): Response
    {
        $headers = ['任务名称', '任务组名', '调用目标字符串', 'cron执行表达式', '计划执行错误策略', '状态', '创建时间', '创建人', '备注'];
        $data = array_map(fn ($r) => [
            $r['jobName'],
            $r['jobGroup'],
            $r['invokeTarget'],
            $r['cronExpression'],
            match ((string) ($r['misfirePolicy'] ?? '3')) {
                '1' => '立即执行',
                '2' => '执行一次',
                default => '放弃执行',
            },
            $r['status'] === '0' ? '正常' : '暂停',
            self::formatExportTime($r['createTime'] ?? null),
            $r['createBy'] ?? '',
            $r['remark'] ?? '',
        ], $rows);
        return self::build('job', $headers, $data);
    }

    public static function exportLogs(array $rows): Response
    {
        $headers = ['任务名称', '任务组名', '调用目标字符串', '日志信息', '执行状态', '异常信息', '创建时间'];
        $data = array_map(fn ($r) => [
            $r['jobName'], $r['jobGroup'], $r['invokeTarget'], $r['jobMessage'],
            $r['status'] === '0' ? '成功' : '失败', $r['exceptionInfo'], self::formatExportTime($r['createTime'] ?? null),
        ], $rows);
        return self::build('jobLog', $headers, $data);
    }

    // 构建 xlsx 二进制并包成下载响应
    private static function build(string $name, array $headers, array $data): Response
    {
        if (!class_exists(Spreadsheet::class)) {
            throw new ApiException('xlsx 组件未安装：请 composer require phpoffice/phpspreadsheet');
        }
        $spreadsheet = new Spreadsheet();
        $sheet = $spreadsheet->getActiveSheet();
        foreach ($headers as $i => $h) {
            $sheet->setCellValue([$i + 1, 1], $h);
        }
        foreach ($data as $r => $cols) {
            foreach (array_values($cols) as $c => $v) {
                $sheet->setCellValue([$c + 1, $r + 2], $v);
            }
        }
        ob_start();
        (new Xlsx($spreadsheet))->save('php://output');
        $content = (string) ob_get_clean();
        return new Response(200, [
            'Content-Type' => 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',
            'Content-Disposition' => 'attachment; filename="' . $name . '.xlsx"',
        ], $content);
    }

    private static function formatExportTime($value): string
    {
        if ($value === null || $value === '') {
            return '';
        }
        return \app\common\Env::formatBizTime((string) $value);
    }
}
