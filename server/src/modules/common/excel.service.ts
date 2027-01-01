import { Injectable, Type } from '@nestjs/common'
import xlsx from 'node-xlsx'
import * as fs from 'fs'

import { luxonFrom } from 'src/common/libs'
import { ApiException } from 'src/common/types'
import { EXCEL_ARR_KRY } from './excel.decorator'
import { ExcelOptionAll, DictDataItem } from './excel.interface'
import { ColumnTypeEnum, ExcelTypeEnum } from './excel.enum'

@Injectable()
export class ExcelService {
  /* 导出 */
  async export<Model, TModel extends Type<Model>>(
    model: TModel,
    list: Model[],
    getDictData?: (dictType: string) => Promise<DictDataItem[]>,
  ) {
    const exportObjArr = Reflect.getMetadata(EXCEL_ARR_KRY, model) ?? []
    const data = await this.formatExport(exportObjArr, list, getDictData)
    const arrBuffer = xlsx.build([
      {
        name: '表格1',
        data,
        options: {},
      },
    ])
    return Buffer.from(arrBuffer)
  }

  /* 导入 */
  async import<TModel extends Type<any>>(model: TModel, file: Express.Multer.File) {
    try {
      const workSheetsFromBuffer = xlsx.parse(fs.readFileSync(file.path))
      const data = workSheetsFromBuffer[0].data
      if (data.length < 2) throw Error('格式错误')
      const importObjArr: ExcelOptionAll[] = Reflect.getMetadata(EXCEL_ARR_KRY, model) ?? []
      const excelData = await this.formatImport(importObjArr)
      if (data[0].toString() !== excelData[0].toString()) throw Error('格式错误')
      const objPropertyArr = data[0] as string[]
      const dataArr = data.slice(2)
      const result = []
      for await (const item of dataArr) {
        const obj = new model()
        objPropertyArr.forEach((item2, index) => {
          const t = importObjArr.find((opt) => opt.propertyKey === item2)?.t
          switch (t) {
            case ColumnTypeEnum.boolean:
              obj[item2] = Boolean(item[index])
              break
            case ColumnTypeEnum.number:
              obj[item2] = Number(item[index])
              break
            case ColumnTypeEnum.string:
              obj[item2] = String(item[index])
              break
            default:
              obj[item2] = item[index]
          }
        })
        result.push(obj)
      }
      return result
    } catch (error) {
      throw new ApiException('文件格式错误')
    }
  }

  /* 导出模板 */
  async importTemplate<TModel extends Type<any>>(model: TModel) {
    const importObjArr = Reflect.getMetadata(EXCEL_ARR_KRY, model) ?? []
    const data = await this.formatImport(importObjArr)
    const arrBuffer = xlsx.build([
      {
        name: '表格1',
        data,
        options: {},
      },
    ])
    return Buffer.from(arrBuffer)
  }

  /* 整理导出数据 */
  private async formatExport(exportObjArr: ExcelOptionAll[], list: any[], getDictData?: (dictType: string) => Promise<DictDataItem[]>) {
    const optionPromiseArr = exportObjArr
      .filter((item) => item.type === ExcelTypeEnum.ALL || item.type === ExcelTypeEnum.EXPORT) //过滤
      .sort((obj, obj2) => obj.sort - obj2.sort) //排序
      .map(async (item) => {
        //获取字典数据
        if (item.dictType) {
          if (!getDictData) throw new ApiException('导出缺少字典解析器')
          item.dictDataArr = await getDictData(item.dictType)
        }
        return item
      })
    const optionArr: ExcelOptionAll[] = await Promise.all(optionPromiseArr)
    const data = []
    data.push(optionArr.map((item) => item.name)) //插入表头
    for (let index = 0; index < list.length; index++) {
      const element = list[index]
      const inArr = optionArr.map((option) => {
        let dataItem = element[option.propertyKey]
        if (option.dateFormat) {
          dataItem = luxonFrom(dataItem).toFormat(option.dateFormat)
        }
        if (option.dictType) {
          const dictData = option.dictDataArr.find((item) => item.dictValue == dataItem)
          dataItem = dictData ? dictData.dictLabel : ''
        }
        if (option.readConverterExp) {
          dataItem = option.readConverterExp[dataItem] ?? ''
        }
        if (option.separator) {
          dataItem = dataItem.join(option.separator)
        }
        if (option.suffix) {
          dataItem = '' + dataItem + option.suffix
        }
        if (option.defaultValue) {
          dataItem = dataItem ?? option.defaultValue
        }
        if (option.formatter) {
          dataItem = option.formatter(dataItem, element)
        }
        switch (option.t) {
          case ColumnTypeEnum.boolean:
            dataItem = Boolean(dataItem)
            break
          case ColumnTypeEnum.string:
            dataItem = String(dataItem)
            break
          case ColumnTypeEnum.number:
            dataItem = Number(dataItem)
            break
          default:
            break
        }
        return dataItem
      })
      data.push(inArr) //插入每行数据
    }
    return data
  }

  // 整理导入模板
  private async formatImport(importObjArr: ExcelOptionAll[]): Promise<[][]> {
    const optionArr: ExcelOptionAll[] = importObjArr
      .filter((item) => item.type === ExcelTypeEnum.ALL || item.type === ExcelTypeEnum.IMPORT) //过滤
      .sort((obj, obj2) => obj.sort - obj2.sort) //排序
    const data = []
    data.push(optionArr.map((item) => item.propertyKey))
    data.push(optionArr.map((item) => (item.required ? item.name + '（必填）' : item.name)))
    return data
  }
}
