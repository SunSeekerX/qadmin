import { ColumnTypeEnum, ExcelTypeEnum } from './excel.enum'

// 字典项最小形态（excel 仅需 value→label 映射，不依赖完整 SysDictData 实体）
export type DictDataItem = {
  dictValue: string
  dictLabel: string
}

export interface ExcelOption {
  // 导出时在excel中排序，值越小越靠前
  sort?: number

  // 导出到Excel中的名字
  name: string

  // 日期格式 luxon token（https://moment.github.io/luxon/#/formatting?id=table-of-tokens）如: yyyy-MM-dd 或 yyyy-MM-dd HH:mm:ss
  dateFormat?: string

  // 如果是字典类型，请设置字典的type值 (如: sys_user_sex)
  dictType?: string

  // 读取内容转表达式 (如: {0:'男人',1:'女',2:'未知'})
  readConverterExp?: any

  // 分隔符，读取字符串组内容
  separator?: string

  // 文字后缀,如% 90 变成90%
  suffix?: string

  // 当值为空时,字段的默认值
  defaultValue?: string

  // 字段类型（0：导出导入；1：仅导出；2：仅导入）
  type?: ExcelTypeEnum

  // 导出格式化函数 value:单元格值 row:当前行
  formatter?: (value: any, row: any) => any

  // 导入时是否必填
  required?: boolean

  // 列类型（导入按此强转单元格值，导出按此强转输出；不填则保持原值）
  t?: ColumnTypeEnum
}
export interface ExcelOptionAll extends ExcelOption {
  // 字段名
  propertyKey: string

  /* 字段值数组 */
  dictDataArr: DictDataItem[]
}
