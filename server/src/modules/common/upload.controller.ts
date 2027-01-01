/*
https://docs.nestjs.com/controllers#controllers
*/

import { Controller, Post, UploadedFile, UploadedFiles, UseInterceptors } from '@nestjs/common'
import { FileInterceptor, FilesInterceptor } from '@nestjs/platform-express'
import { ApiTags } from '@nestjs/swagger'

import { env } from 'src/common/env'
import { UPLOAD_MAX_FILE_SIZE, uploadFileFilter } from 'src/common/upload_filter'
import { saveLocalUpload } from 'src/shared/file_storage'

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
