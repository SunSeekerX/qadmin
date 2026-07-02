import { Module } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'

import { BizIsay } from './isay.entities'
import { IsayController } from './isay.controller'
import { IsayService } from './isay.service'

@Module({
  imports: [TypeOrmModule.forFeature([BizIsay])],
  controllers: [IsayController],
  providers: [IsayService],
})
export class IsayModule {}
