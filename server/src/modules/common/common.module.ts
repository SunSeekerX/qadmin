import { Global, Module } from '@nestjs/common'

import { SystemModule } from 'src/modules/system/system.module'
import { ExcelService } from './excel.service'
import { UploadController } from './upload.controller'

@Global()
@Module({
  imports: [SystemModule],
  controllers: [UploadController],
  providers: [ExcelService],
  exports: [ExcelService],
})
export class CommonModule {}
