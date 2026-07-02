import { Controller, Get, Param, Query } from '@nestjs/common'
import { ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { getCatalog, supportedLangs, t } from 'src/common/i18n/i18n'

@ApiTags('国际化')
@Controller('system/i18n')
export class I18nController {
  /* 支持的语言列表，公开 */
  @decorators.Public()
  @Get('langs')
  @ApiOperation({ summary: '支持的语言列表' })
  langs() {
    return supportedLangs()
  }

  /* 某语言的完整文案包，前端 i18n 拉取，公开 */
  @decorators.Public()
  @Get('catalog/:lang')
  @ApiOperation({ summary: '语言文案包' })
  catalog(@Param('lang') lang: string) {
    return getCatalog(lang)
  }

  /* 翻译单个 key（按 Accept-Language），公开 */
  @decorators.Public()
  @Get('t')
  @ApiOperation({ summary: '翻译指定 key' })
  translate(@Query('key') key: string) {
    return t(key)
  }
}
