package com.qadmin.common

import jakarta.servlet.http.HttpServletResponse
import org.apache.poi.ss.usermodel.Workbook
import org.apache.poi.xssf.usermodel.XSSFWorkbook
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

// 简单 POI 导出：表头 + 行数据 → xlsx 写入响应流
fun writeExcel(response: HttpServletResponse, fileName: String, headers: List<String>, rows: List<List<String>>) {
    response.contentType = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
    val encoded = URLEncoder.encode(fileName, StandardCharsets.UTF_8).replace("+", "%20")
    response.setHeader("Content-Disposition", "attachment; filename=\"$fileName\"; filename*=UTF-8''$encoded")
    val workbook: Workbook = XSSFWorkbook()
    try {
        val sheet = workbook.createSheet("Sheet1")
        val headerRow = sheet.createRow(0)
        headers.forEachIndexed { i, h -> headerRow.createCell(i).setCellValue(h) }
        rows.forEachIndexed { r, row ->
            val excelRow = sheet.createRow(r + 1)
            row.forEachIndexed { c, value -> excelRow.createCell(c).setCellValue(value) }
        }
        workbook.write(response.outputStream)
        response.outputStream.flush()
    } finally {
        workbook.close()
    }
}
