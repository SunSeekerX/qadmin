import { Module } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'

import { ApiAccessService } from './api_access.service'
import { ApiErrorService } from './api_error.service'
import { ApiAccessConfigEntity } from './api_access_config.entity'
import { ApiObservabilityInterceptor } from './api_log.interceptor'
import { ApiAccessController, ApiErrorController } from './api_log.controller'

@Module({
  imports: [TypeOrmModule.forFeature([ApiAccessConfigEntity])],
  controllers: [ApiAccessController, ApiErrorController],
  providers: [ApiAccessService, ApiErrorService, ApiObservabilityInterceptor],
  exports: [ApiAccessService, ApiErrorService, ApiObservabilityInterceptor],
})
export class ApiObservabilityModule {}
