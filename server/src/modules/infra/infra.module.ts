import { Module } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'

import { MonitorModule } from 'src/modules/monitor/monitor.module'
import { InfraApiAccessLog, InfraApiErrorLog, InfraFileRecord, InfraFileConfig } from './infra.entities'
import { ApiLogService } from './api_log.service'
import { ApiLogController } from './api_log.controller'
import { ApiLogCleanupJob } from './api_log_cleanup.job'
import { FileService } from './file.service'
import { FileController } from './file.controller'

@Module({
  imports: [
    TypeOrmModule.forFeature([InfraApiAccessLog, InfraApiErrorLog, InfraFileRecord, InfraFileConfig]),
    MonitorModule,
  ],
  controllers: [ApiLogController, FileController],
  providers: [ApiLogService, ApiLogCleanupJob, FileService],
  exports: [ApiLogService],
})
export class InfraModule {}
