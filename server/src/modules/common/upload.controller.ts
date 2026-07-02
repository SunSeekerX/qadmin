/*
https://docs.nestjs.com/controllers#controllers
*/

import { Controller, Post, UploadedFile, UploadedFiles, UseInterceptors } from '@nestjs/common'
import { FileInterceptor, FilesInterceptor } from '@nestjs/platform-express'
import { ApiTags } from '@nestjs/swagger'

import { ApiException } from 'src/common/types'
import { env } from 'src/common/env'
import { saveLocalUpload } from 'src/shared/file_storage'

export const UPLOAD_MAX_FILE_SIZE = 20 * 1024 * 1024

// 扩展名白名单过滤工厂：非白名单一律拒绝（含无扩展名）
const makeExtFilter = (allowed: Set<string>) => (_req, file, callback) => {
  const name = String(file?.originalname || '')
  const dot = name.lastIndexOf('.')
  const ext = dot >= 0 ? name.slice(dot + 1).toLowerCase() : ''
  if (allowed.has(ext)) return callback(null, true)
  callback(new ApiException(`不支持的上传文件类型: ${ext ? '.' + ext : '无扩展名'}`), false)
}

// 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行等（同源静态托管下可被利用做 XSS/钓鱼）
export const uploadFileFilter = makeExtFilter(new Set([
  'jpg', 'jpeg', 'png', 'gif', 'webp', 'bmp', 'ico',
  'pdf', 'doc', 'docx', 'xls', 'xlsx', 'ppt', 'pptx', 'csv', 'txt', 'zip',
]))

// 用户导入等场景：只允许 Excel / CSV
export const excelImportFilter = makeExtFilter(new Set(['xlsx', 'xls', 'csv']))

const uploadOptions = { limits: { fileSize: UPLOAD_MAX_FILE_SIZE }, fileFilter: uploadFileFilter }

@ApiTags('文件上传')
@Controller('common')
export class UploadController {
  // 单文件上传：落盘到 uploadPath，返回 /upload 路径（决策见 shared/file_storage.saveLocalUpload）
  @Post('upload')
  @UseInterceptors(FileInterceptor('file', uploadOptions))
  async uploadFile(@UploadedFile() file: Express.Multer.File) {
    const fileName = await saveLocalUpload(file, env.uploadPath)
    return { fileName, originalname: file.originalname, mimetype: file.mimetype, size: file.size }
  }

  // 数组文件上传（最多 20 个）
  @Post('uploads')
  @UseInterceptors(FilesInterceptor('files', 20, uploadOptions))
  async uploadFils(@UploadedFiles() files: Array<Express.Multer.File>) {
    return Promise.all(
      files.map(async (file) => {
        const fileName = await saveLocalUpload(file, env.uploadPath)
        return { fileName, originalname: file.originalname, mimetype: file.mimetype, size: file.size }
      }),
    )
  }
}
