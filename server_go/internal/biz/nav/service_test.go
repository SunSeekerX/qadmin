package nav

import (
	"errors"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/internal/biz/nav/model"
)

func TestNavCategoryLockPrecedesChildWrites(t *testing.T) {
	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	defer sqlDB.Close()
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: sqlDB, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	svc := NewNavService(db)
	lock := "SELECT .*biz_nav_category.*ORDER BY id FOR UPDATE"
	mock.ExpectBegin()
	mock.ExpectQuery(lock).WithArgs(2).WillReturnRows(sqlmock.NewRows([]string{"id"}).AddRow(2))
	mock.ExpectExec("INSERT INTO .*biz_nav_website").WillReturnResult(sqlmock.NewResult(4, 1))
	mock.ExpectCommit()
	if err := svc.CreateWebsite(&model.BizNavWebsite{CategoryID: 2}, "test"); err != nil {
		t.Fatal(err)
	}
	mock.ExpectBegin()
	mock.ExpectQuery(lock).WithArgs(2).WillReturnRows(sqlmock.NewRows([]string{"id"}).AddRow(2))
	mock.ExpectExec("DELETE FROM .*biz_nav_website").WithArgs(2).WillReturnResult(sqlmock.NewResult(0, 1))
	mock.ExpectExec("DELETE FROM .*biz_nav_category").WithArgs(2).WillReturnResult(sqlmock.NewResult(0, 1))
	mock.ExpectCommit()
	if err := svc.DeleteCategoryByIDs([]int{2}); err != nil {
		t.Fatal(err)
	}
	mock.ExpectBegin()
	mock.ExpectQuery(lock).WithArgs(2).WillReturnRows(sqlmock.NewRows([]string{"id"}))
	mock.ExpectRollback()
	if err := svc.CreateWebsite(&model.BizNavWebsite{CategoryID: 2}, "test"); !errors.Is(err, ErrNotFound) {
		t.Fatalf("create after delete: %v", err)
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
