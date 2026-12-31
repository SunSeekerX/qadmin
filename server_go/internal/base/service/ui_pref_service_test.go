package service

import (
	"fmt"
	"regexp"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/internal/base/dto"
)

func TestPaginationContractAndPrefNormalization(t *testing.T) {
	if got := ParsePageSizes("[10,20,30,50,100,200,300,500,1000]"); len(got) != 9 || got[8] != 1000 {
		t.Fatalf("expected 1000 tier accepted, got %v", got)
	}
	if got := ParsePageSizes("[10,20,2000]"); got != nil {
		t.Fatalf("expected out-of-range config rejected, got %v", got)
	}
	if got := ParsePageSizes("[0,10,20]"); got != nil {
		t.Fatalf("expected non-positive config rejected, got %v", got)
	}

	raw := map[string]int{
		"system:user": 1000,
		"over:limit":  2000,
		"between":     750,
		"zero":        0,
		"neg":         -5,
	}
	gotDefault := NormalizePaginationMap(raw, nil)
	if gotDefault["system:user"] != 1000 || gotDefault["over:limit"] != 1000 || gotDefault["between"] != 500 {
		t.Fatalf("unexpected default normalization: %v", gotDefault)
	}
	if _, exists := gotDefault["zero"]; exists {
		t.Fatalf("zero preference should be dropped: %v", gotDefault)
	}
	if _, exists := gotDefault["neg"]; exists {
		t.Fatalf("negative preference should be dropped: %v", gotDefault)
	}

	gotCapped := NormalizePaginationMap(raw, []int{10, 20, 50, 500})
	if gotCapped["system:user"] != 500 || gotCapped["over:limit"] != 500 {
		t.Fatalf("expected preferences exceeding configured max tier corrected to 500: %v", gotCapped)
	}

	pNum, pSize := NormalizePageParams(0, 1500)
	if pNum != 1 || pSize != 1000 {
		t.Fatalf("NormalizePageParams(0, 1500) = (%d, %d), want (1, 1000)", pNum, pSize)
	}
}

func TestPaginationFirstSaveLocksOwnerBeforeMissingPreference(t *testing.T) {
	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	defer sqlDB.Close()
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: sqlDB, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	svc := NewUiPrefService(db)
	for i, key := range []string{"users", "notice"} {
		mock.ExpectBegin()
		mock.ExpectQuery("SELECT .*FROM .sys_user. WHERE user_id = .*FOR UPDATE").WithArgs(42, 1).
			WillReturnRows(sqlmock.NewRows([]string{"user_id"}).AddRow(42))
		rows := sqlmock.NewRows([]string{"id", "user_id", "pagination"})
		if i == 1 {
			rows.AddRow(1, 42, `{"users":100}`)
		}
		mock.ExpectQuery("SELECT .*sys_ui_pref.*FOR UPDATE").WillReturnRows(rows)
		if i == 0 {
			mock.ExpectExec("INSERT INTO .sys_ui_pref.").WillReturnResult(sqlmock.NewResult(1, 1))
		} else {
			mock.ExpectExec("UPDATE .*sys_ui_pref").WithArgs(`{"notice":100,"users":100}`, sqlmock.AnyArg(), 1).
				WillReturnResult(sqlmock.NewResult(0, 1))
		}
		mock.ExpectCommit()
		if err := svc.SetPagination(42, key, 100); err != nil {
			t.Fatal(err)
		}
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestPaginationCorrectionPersistsAcrossTierExpansion(t *testing.T) {
	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	defer sqlDB.Close()
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: sqlDB, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	svc := NewUiPrefService(db)
	for i, tiers := range []string{"[10,500]", "[10,500,1000]"} {
		stored := []string{`{"users":1000}`, `{"users":500}`}[i]
		mock.ExpectBegin()
		mock.ExpectQuery("SELECT .*sys_ui_pref.*FOR UPDATE").
			WillReturnRows(sqlmock.NewRows([]string{"id", "user_id", "pagination"}).AddRow(1, 42, stored))
		mock.ExpectQuery("SELECT .*sys_config.*config_key").WithArgs("pagination_page_sizes_admin", 1).
			WillReturnRows(sqlmock.NewRows([]string{"config_value"}).AddRow(tiers))
		if i == 0 {
			mock.ExpectExec("UPDATE .*sys_ui_pref").WithArgs(`{"users":500}`, sqlmock.AnyArg(), 1).
				WillReturnResult(sqlmock.NewResult(0, 1))
		}
		mock.ExpectCommit()
		values, sizes, err := svc.GetPagination(42)
		if err != nil || values["users"] != 500 || len(sizes) != i+2 {
			t.Fatalf("unexpected preference: %v, %v", values, err)
		}
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestUserListPaging1000And500Tiers(t *testing.T) {
	for _, tc := range []struct {
		total    int
		pageSize int
		expected []int
	}{
		{total: 501, pageSize: 1000, expected: []int{501}},
		{total: 1000, pageSize: 1000, expected: []int{1000}},
		{total: 1200, pageSize: 1000, expected: []int{1000, 200}},
		{total: 1200, pageSize: 500, expected: []int{500, 500, 200}},
	} {
		t.Run(fmt.Sprintf("total=%d_size=%d", tc.total, tc.pageSize), func(t *testing.T) {
			sqlDB, mock, err := sqlmock.New()
			if err != nil {
				t.Fatal(err)
			}
			t.Cleanup(func() { sqlDB.Close() })
			db, err := gorm.Open(mysql.New(mysql.Config{Conn: sqlDB, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
			if err != nil {
				t.Fatal(err)
			}

			svc := NewUserService(db)
			seen := make(map[int]bool, tc.total)
			for idx, expectCount := range tc.expected {
				pageNum := idx + 1
				offset := (pageNum - 1) * tc.pageSize
				mock.ExpectQuery(regexp.QuoteMeta("SELECT count(*) FROM sys_user AS user LEFT JOIN sys_dept AS dept ON user.dept_dept_id = dept.dept_id WHERE user.del_flag = '0'")).
					WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(tc.total))

				rows := sqlmock.NewRows([]string{"user_id", "user_name", "del_flag"})
				for i := 1; i <= expectCount; i++ {
					uid := offset + i
					rows.AddRow(uid, fmt.Sprintf("u%d", uid), "0")
				}
				expectedSQL := "SELECT user.*, dept.dept_name AS dept_dept_name FROM sys_user AS user LEFT JOIN sys_dept AS dept ON user.dept_dept_id = dept.dept_id WHERE user.del_flag = '0' ORDER BY user.create_time ASC, user.user_id ASC LIMIT ?"
				if offset > 0 {
					expectedSQL += " OFFSET ?"
					mock.ExpectQuery(regexp.QuoteMeta(expectedSQL)).WithArgs(tc.pageSize, offset).WillReturnRows(rows)
				} else {
					mock.ExpectQuery(regexp.QuoteMeta(expectedSQL)).WithArgs(tc.pageSize).WillReturnRows(rows)
				}

				nPage, nSize := NormalizePageParams(pageNum, tc.pageSize)
				gotRows, gotTotal, err := svc.List(dto.UserListReq{PageNum: nPage, PageSize: nSize}, "")
				if err != nil {
					t.Fatalf("page %d failed: %v", pageNum, err)
				}
				if int(gotTotal) != tc.total {
					t.Fatalf("page %d total=%d want %d", pageNum, gotTotal, tc.total)
				}
				if len(gotRows) != expectCount {
					t.Fatalf("page %d len=%d want %d", pageNum, len(gotRows), expectCount)
				}
				for _, u := range gotRows {
					if seen[u.UserID] {
						t.Fatalf("duplicate user_id %d across pages", u.UserID)
					}
					seen[u.UserID] = true
				}
			}
			if len(seen) != tc.total {
				t.Fatalf("unique ids=%d want %d", len(seen), tc.total)
			}
			if err := mock.ExpectationsWereMet(); err != nil {
				t.Fatal(err)
			}
		})
	}
}
