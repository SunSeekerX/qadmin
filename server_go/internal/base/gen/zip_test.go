package gen

import (
	"archive/zip"
	"bytes"
	"io"
	"strings"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"
)

func TestBatchGenCodeProducesDownloadableZIP(t *testing.T) {
	raw, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	defer raw.Close()
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: raw, SkipInitializeWithVersion: true}), &gorm.Config{})
	if err != nil {
		t.Fatal(err)
	}
	mock.ExpectQuery("SELECT .* FROM `gen_table` WHERE table_name IN").WithArgs("first", "second").WillReturnRows(sqlmock.NewRows([]string{"table_id", "table_name", "class_name", "module_name", "business_name"}).AddRow(1, "first", "First", "demo", "first").AddRow(2, "second", "Second", "demo", "second"))
	mock.ExpectQuery("SELECT .* FROM `gen_table_column` WHERE table_id IN").WithArgs(1, 2).WillReturnRows(sqlmock.NewRows([]string{"table_id", "column_name", "java_field", "java_type", "is_pk"}).AddRow(1, "id", "id", "Long", "1").AddRow(2, "id", "id", "Long", "1"))
	data, err := NewGenService(db).BatchGenCode([]string{"first", "second"})
	if err != nil {
		t.Fatal(err)
	}
	archive, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil {
		t.Fatal(err)
	}
	if len(archive.File) != 14 {
		t.Fatalf("expected two complete 7-file templates, got %d", len(archive.File))
	}
	for _, f := range archive.File {
		if strings.Contains(f.Name, "..") || strings.HasPrefix(f.Name, "/") {
			t.Fatal("unsafe archive path", f.Name)
		}
		r, err := f.Open()
		if err != nil {
			t.Fatal(err)
		}
		content, err := io.ReadAll(r)
		r.Close()
		if err != nil || len(content) == 0 {
			t.Fatalf("empty/bad artifact %s: %v", f.Name, err)
		}
	}
	if err = mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
