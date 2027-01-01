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

func TestNavPagingAppliesFiltersBeforePagination(t *testing.T) {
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

	mock.ExpectQuery("SELECT count\\(\\*\\) FROM `biz_nav_category` WHERE name LIKE \\? AND remark LIKE \\?").
		WithArgs("%AI%", "%常用%").
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(1))
	mock.ExpectQuery("SELECT \\* FROM `biz_nav_category` WHERE name LIKE \\? AND remark LIKE \\? ORDER BY sort ASC, create_time ASC LIMIT \\?").
		WithArgs("%AI%", "%常用%", 10).
		WillReturnRows(sqlmock.NewRows([]string{"id", "name", "sort", "remark"}).AddRow(3, "AI 平台", 3, "常用"))
	rows, total, err := svc.GetCategoriesPaging("AI", "常用", 0, 10)
	if err != nil || total != 1 || len(rows) != 1 || rows[0].Name != "AI 平台" {
		t.Fatalf("categories paging mismatch: rows=%v total=%d err=%v", rows, total, err)
	}

	mock.ExpectQuery("SELECT count\\(\\*\\) FROM `biz_nav_website` WHERE categoryId = \\? AND name LIKE \\? AND url LIKE \\?").
		WithArgs(1, "%Git%", "%github.com%").
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(1))
	mock.ExpectQuery("SELECT \\* FROM `biz_nav_website` WHERE categoryId = \\? AND name LIKE \\? AND url LIKE \\? ORDER BY sort ASC, create_time ASC LIMIT \\?").
		WithArgs(1, "%Git%", "%github.com%", 10).
		WillReturnRows(sqlmock.NewRows([]string{"id", "name", "url", "categoryId"}).AddRow(1, "GitHub", "https://github.com", 1))
	wRows, wTotal, err := svc.GetWebsitesByCategoryPaging(1, "Git", "github.com", 0, 10)
	if err != nil || wTotal != 1 || len(wRows) != 1 || wRows[0].Name != "GitHub" {
		t.Fatalf("websites paging mismatch: rows=%v total=%d err=%v", wRows, wTotal, err)
	}

	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestIsReachableProbeStatus(t *testing.T) {
	for _, code := range []int{200, 204, 301, 302, 307, 308, 405, 501} {
		if !isReachableProbeStatus(code) {
			t.Fatalf("expected status %d to be reachable", code)
		}
	}
	for _, code := range []int{0, 199, 400, 401, 403, 404, 500, 502, 503} {
		if isReachableProbeStatus(code) {
			t.Fatalf("expected status %d to be unreachable", code)
		}
	}
}
