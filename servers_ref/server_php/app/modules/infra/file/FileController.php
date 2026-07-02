<?php

namespace app\modules\infra\file;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;
use app\common\UploadSecurity;

// 文件管理控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log
// 路由顺序：config/* 与 list/download 等具体段须在裸 {ids} 删除前注册（见 routes.php）
class FileController
{
    // 上传文件：需登录 + infra:file:add（对齐 NestJS）。响应嵌套在 data 下：{code,msg,data:{id,name,url,size}}
    #[RequiresPermissions('infra:file:add')]
    public function upload(Request $request): Response
    {
        $file = $request->file('file');
        if (!$file || !$file->isValid()) {
            throw new ApiException('未接收到上传文件');
        }
        // 上传安全：扩展名白名单 + 20MB 限制（对齐 NestJS uploadFileFilter/UPLOAD_MAX_FILE_SIZE）。落盘仍走可配置存储
        UploadSecurity::assertExt($file->getUploadName());
        UploadSecurity::assertSize((int) $file->getSize());
        $payload = FileService::upload([
            'name' => $file->getUploadName(),
            'mime' => $file->getUploadMimeType(),
            'size' => $file->getSize(),
            'content' => file_get_contents($file->getRealPath()),
        ]);
        return Result::raw(['data' => $payload]);
    }

    // 下载文件：需登录 + infra:file:query（对齐 NestJS 已移除 @Public，防匿名按自增 id 枚举下载 IDOR）。直接写字节，不走 envelope；Content-Disposition 文件名 encodeURIComponent
    #[RequiresPermissions('infra:file:query')]
    public function download(Request $request, $id): Response
    {
        $result = FileService::getContent((int) $id);
        $record = $result['record'];
        $type = ($record->type !== null && $record->type !== '') ? $record->type : 'application/octet-stream';
        $filename = self::encodeUriComponent($record->name);
        return new Response(200, [
            'Content-Type' => $type,
            'Content-Disposition' => "attachment; filename=\"$filename\"",
        ], $result['content']);
    }

    // ========== 存储配置（须在文件通用路由前声明，避免段冲突误判） ==========

    // 分页查询存储配置
    #[RequiresPermissions('infra:file-config:query')]
    public function configList(Request $request): Response
    {
        [$name, $skip, $take] = self::parseListQuery($request->get());
        $result = FileService::configList($name, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 新增存储配置
    #[RequiresPermissions('infra:file-config:add')]
    #[OperLog(title: '文件存储配置', businessType: BusinessType::INSERT)]
    public function addConfig(Request $request): Response
    {
        FileService::addConfig(self::validateConfigBody($request, false));
        return Result::ok();
    }

    // 编辑存储配置
    #[RequiresPermissions('infra:file-config:edit')]
    #[OperLog(title: '文件存储配置', businessType: BusinessType::UPDATE)]
    public function updateConfig(Request $request): Response
    {
        FileService::updateConfig(self::validateConfigBody($request, true));
        return Result::ok();
    }

    // 设为主配置
    #[RequiresPermissions('infra:file-config:edit')]
    public function setMaster(Request $request, $id): Response
    {
        FileService::setMaster((int) $id);
        return Result::ok();
    }

    // 删除存储配置：逗号分隔 id
    #[RequiresPermissions('infra:file-config:remove')]
    public function deleteConfig(Request $request, $ids): Response
    {
        FileService::deleteConfig(self::parseIds($ids));
        return Result::ok();
    }

    // ========== 文件 ==========

    // 分页查询文件
    #[RequiresPermissions('infra:file:query')]
    public function list(Request $request): Response
    {
        [$name, $skip, $take] = self::parseListQuery($request->get());
        $result = FileService::fileList($name, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 删除文件：逗号分隔 id
    #[RequiresPermissions('infra:file:remove')]
    #[OperLog(title: '文件', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $ids): Response
    {
        FileService::deleteFile(self::parseIds($ids));
        return Result::ok();
    }

    // 校验配置请求体：whitelist 取 name/storage/config/master；isUpdate 时 id 必填。remark 不写（对齐 NestJS service 忽略）
    private static function validateConfigBody(Request $request, bool $isUpdate): array
    {
        $name = $request->post('name');
        $storage = $request->post('storage');
        $config = $request->post('config');
        $master = $request->post('master');
        if (!is_string($name) || !is_string($storage) || !is_array($config)) {
            throw new ApiException('参数校验失败', 400);
        }
        if (!in_array($storage, ['local', 's3', 'ftp', 'sftp'], true)) {
            throw new ApiException('不支持的存储类型: ' . $storage, 400);
        }
        $dto = [
            'name' => $name,
            'storage' => $storage,
            'config' => $config,
            'master' => is_string($master) ? $master : null,
        ];
        if ($isUpdate) {
            $id = $request->post('id');
            if (!is_numeric($id)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['id'] = (int) $id;
        }
        return $dto;
    }

    // 解析 list 过滤 + 分页：name 仅 truthy 时过滤；pageSize 缺省时 take=0（复刻 TypeORM LIMIT 0）
    private static function parseListQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $name = isset($src['name']) && is_string($src['name']) && $src['name'] !== '' ? $src['name'] : null;
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        return [$name, $skip, $pageSize];
    }

    // 解析逗号分隔 id 段：每段须为数字（对齐 ParseArrayPipe），非数字 -> 400
    private static function parseIds($ids): array
    {
        $parts = explode(',', (string) $ids);
        foreach ($parts as $part) {
            if (!is_numeric($part)) {
                throw new ApiException('Validation failed (numeric string is expected)', 400);
            }
        }
        return array_map('intval', $parts);
    }

    // 复刻 JS encodeURIComponent：不转义 A-Za-z0-9 与 - _ . ! ~ * ' ( )
    private static function encodeUriComponent(string $str): string
    {
        return preg_replace_callback('/[^A-Za-z0-9\-_.!~*\'()]/', fn ($m) => rawurlencode($m[0]), $str);
    }
}
