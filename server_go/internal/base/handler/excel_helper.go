package handler

import (
	"bytes"
	"fmt"
	"io"
	"mime/multipart"
	"net/http"

	"github.com/xuri/excelize/v2"
)

type excelColumn struct {
	key   string
	label string
}

func writeExcelWorkbook(columns []excelColumn, rows []map[string]interface{}) ([]byte, error) {
	workbook := excelize.NewFile()
	sheetName := workbook.GetSheetName(0)

	for index, column := range columns {
		cell, _ := excelize.CoordinatesToCellName(index+1, 1)
		if err := workbook.SetCellValue(sheetName, cell, column.label); err != nil {
			return nil, err
		}
	}

	for rowIndex, row := range rows {
		for columnIndex, column := range columns {
			cell, _ := excelize.CoordinatesToCellName(columnIndex+1, rowIndex+2)
			if err := workbook.SetCellValue(sheetName, cell, row[column.key]); err != nil {
				return nil, err
			}
		}
	}

	buffer, err := workbook.WriteToBuffer()
	if err != nil {
		return nil, err
	}
	return buffer.Bytes(), nil
}

func writeExcelTemplate(keys []string, labels []string) ([]byte, error) {
	workbook := excelize.NewFile()
	sheetName := workbook.GetSheetName(0)

	for index, key := range keys {
		cell, _ := excelize.CoordinatesToCellName(index+1, 1)
		if err := workbook.SetCellValue(sheetName, cell, key); err != nil {
			return nil, err
		}
	}
	for index, label := range labels {
		cell, _ := excelize.CoordinatesToCellName(index+1, 2)
		if err := workbook.SetCellValue(sheetName, cell, label); err != nil {
			return nil, err
		}
	}

	buffer, err := workbook.WriteToBuffer()
	if err != nil {
		return nil, err
	}
	return buffer.Bytes(), nil
}

func sendExcelFile(c Writer, filename string, content []byte) {
	c.Header("Content-Type", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet")
	c.Header("Content-Disposition", fmt.Sprintf(`attachment; filename="%s"`, filename))
	c.Header("Content-Length", fmt.Sprintf("%d", len(content)))
	c.Data(http.StatusOK, "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", content)
}

type Writer interface {
	Header(string, string)
	Data(int, string, []byte)
}

func readExcelRows(fileHeader *multipart.FileHeader) ([][]string, error) {
	file, err := fileHeader.Open()
	if err != nil {
		return nil, err
	}
	defer file.Close()

	buffer := bytes.NewBuffer(nil)
	if _, err := io.Copy(buffer, file); err != nil {
		return nil, err
	}

	return readExcelRowsFromBytes(buffer.Bytes())
}

func readExcelRowsFromBytes(data []byte) ([][]string, error) {
	workbook, err := excelize.OpenReader(bytes.NewReader(data))
	if err != nil {
		return nil, err
	}

	sheetName := workbook.GetSheetName(0)
	if sheetName == "" {
		return nil, fmt.Errorf("empty workbook")
	}
	return workbook.GetRows(sheetName)
}
