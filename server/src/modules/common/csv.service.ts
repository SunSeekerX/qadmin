import { Injectable } from '@nestjs/common'

import { luxonFrom } from 'src/common/libs'

@Injectable()
export class CsvService {
  // CSV 导出 - 支持选择列
  async export<T>(data: T[], options: {
    columns?: string[], // 选择导出的列
    headers?: { [key: string]: string }, // 自定义列名映射
    dateFormat?: string, // 日期格式
    separator?: string, // CSV 分隔符，默认逗号
    encoding?: BufferEncoding, // 编码，默认 utf8
    addBom?: boolean, // 是否添加BOM，默认true，方便Excel识别UTF-8
  } = {}) {
    const {
      columns = null,
      headers = {},
      dateFormat = 'yyyy-MM-dd HH:mm:ss',
      separator = ',',
      encoding = 'utf8',
      addBom = true,
    } = options

    if (!data || data.length === 0) {
      return Buffer.from('', encoding)
    }

    // 获取列名
    const allColumns = Object.keys(data[0])
    const selectedColumns = columns || allColumns

    // 构建表头
    const headerRow = selectedColumns.map(col => headers[col] || col)

    // 构建数据行
    const dataRows = data.map(item => {
      return selectedColumns.map(col => {
        let value = item[col]

        // 处理日期格式
        if (value && (value instanceof Date || (typeof value === 'string' && !isNaN(Date.parse(value))))) {
          value = luxonFrom(value).toFormat(dateFormat)
        }

        // 处理 null/undefined
        if (value === null || value === undefined) {
          value = ''
        }

        // 处理包含分隔符或换行符的值，用双引号包围
        const stringValue = String(value)
        if (stringValue.includes(separator) || stringValue.includes('\n') || stringValue.includes('\r') || stringValue.includes('"')) {
          // 转义双引号（用两个双引号表示一个双引号）
          const escapedValue = stringValue.replace(/"/g, '""')
          return `"${escapedValue}"`
        }

        return stringValue
      })
    })

    // 组合所有行
    const allRows = [headerRow, ...dataRows]

    // 转换为 CSV 字符串
    const csvString = allRows.map(row => row.join(separator)).join('\n')

    const content = addBom ? `﻿${csvString}` : csvString

    return Buffer.from(content, encoding)
  }

  // 简单的实体导出（类似 Excel 服务的格式）
  async exportEntity<Model, TModel extends any>(entity: TModel, list: Model[], options: {
    columns?: string[],
    headers?: { [key: string]: string },
    dateFormat?: string,
    separator?: string,
  } = {}) {
    return this.export(list, options)
  }
}
