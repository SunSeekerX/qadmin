import { Module } from '@nestjs/common'
import { TypeOrmModule } from '@nestjs/typeorm'

import { GenController } from './gen.controller'
import { GenService } from './gen.service'
import { GenTable, GenTableColumn } from './gen.entities'

@Module({
  imports: [TypeOrmModule.forFeature([GenTable, GenTableColumn])],
  controllers: [GenController],
  providers: [GenService],
})
export class ToolModule {}
