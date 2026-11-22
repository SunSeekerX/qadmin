package service

import (
	"errors"
	"regexp"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"
)

func TestUserDetailTenantScopeAndOptions(t *testing.T) {
	for _, example := range []struct {
		name, scope string
		exists      bool
	}{
		{"self", "user.user_id = 7", true},
		{"department", "dept.dept_id = 4", true},
		{"admin-all", "", true},
		{"foreign-or-outside-scope", "user.user_id = 8", false},
	} {
		t.Run(example.name, func(t *testing.T) {
			sql, mock, err := sqlmock.New()
			if err != nil {
				t.Fatal(err)
			}
			t.Cleanup(func() { sql.Close() })
			db, err := gorm.Open(mysql.New(mysql.Config{Conn: sql, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
			if err != nil {
				t.Fatal(err)
			}
			mock.ExpectQuery(regexp.QuoteMeta("SELECT * FROM `sys_post` WHERE tenant_id = ? ORDER BY post_sort")).WithArgs(1).
				WillReturnRows(sqlmock.NewRows([]string{"post_id", "post_name"}).AddRow(11, "tenant-one-post"))
			mock.ExpectQuery(regexp.QuoteMeta("SELECT * FROM `sys_role` WHERE del_flag = '0' AND tenant_id = ? ORDER BY role_sort")).WithArgs(1).
				WillReturnRows(sqlmock.NewRows([]string{"role_id", "role_name"}).AddRow(12, "tenant-one-role"))
			query := "SELECT user.* FROM sys_user AS user LEFT JOIN sys_dept AS dept ON user.dept_dept_id = dept.dept_id WHERE (user.user_id = ? AND user.del_flag = '0') AND user.tenant_id = ?"
			if example.scope != "" {
				query += " AND " + example.scope
			}
			rows := sqlmock.NewRows([]string{"user_id", "user_name", "tenant_id", "del_flag"})
			if example.exists {
				rows.AddRow(7, "tenant-one-user", 1, "0")
			}
			mock.ExpectQuery(regexp.QuoteMeta(query+" LIMIT ?")).WithArgs(7, 1, 1).WillReturnRows(rows)
			if example.exists {
				mock.ExpectQuery("SELECT post_id FROM sys_user_post WHERE user_id = ").WithArgs(7).WillReturnRows(sqlmock.NewRows([]string{"post_id"}))
				mock.ExpectQuery("SELECT role_id FROM sys_user_role WHERE user_id = ").WithArgs(7).WillReturnRows(sqlmock.NewRows([]string{"role_id"}))
				mock.ExpectQuery("SELECT p.\\* FROM sys_post p INNER JOIN sys_user_post up").WithArgs(7).WillReturnRows(sqlmock.NewRows([]string{"post_id"}))
				mock.ExpectQuery("SELECT r.\\* FROM sys_role r INNER JOIN sys_user_role ur").WithArgs(7).WillReturnRows(sqlmock.NewRows([]string{"role_id"}))
			}
			owner := 1
			result, err := NewUserService(db).GetUserWithRolesAndPosts(7, &owner, example.scope)
			if example.exists {
				if err != nil {
					t.Fatal(err)
				}
				if len(result["posts"].([]map[string]interface{})) != 1 || len(result["roles"].([]map[string]interface{})) != 1 {
					t.Fatalf("wrong scoped options: %v", result)
				}
			} else if !errors.Is(err, gorm.ErrRecordNotFound) {
				t.Fatalf("out-of-scope detail result=%v err=%v", result, err)
			}
			if err := mock.ExpectationsWereMet(); err != nil {
				t.Fatal(err)
			}
		})
	}
}
