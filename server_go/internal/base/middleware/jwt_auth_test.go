package middleware

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"

	"github.com/alicebob/miniredis/v2"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"

	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
)

func TestLoadAdminProfileFromRedis(t *testing.T) {
	mr, err := miniredis.Run()
	if err != nil {
		t.Fatalf("miniredis: %v", err)
	}
	defer mr.Close()

	client := redis.NewClient(&redis.Options{Addr: mr.Addr()})
	defer client.Close()

	ctx := context.Background()
	_ = mr.Set(rediskey.AdminName(7), "alice")
	_ = mr.Set(rediskey.AdminNickName(7), "Alice")
	_ = mr.Set(rediskey.AdminDeptID(7), "12")
	_ = mr.Set(rediskey.AdminDeptName(7), "R&D")

	u, n, dID, dName, err := loadAdminProfileFromRedis(ctx, client, 7)
	if err != nil {
		t.Fatalf("unexpected error: %v", err)
	}
	if u != "alice" || n != "Alice" || dID != "12" || dName != "R&D" {
		t.Fatalf("got (%q,%q,%q,%q)", u, n, dID, dName)
	}

	// 无部门用户（dept_id / dept_name 缺失）不应报错，返回空串
	_ = mr.Set(rediskey.AdminName(8), "bob")
	_ = mr.Set(rediskey.AdminNickName(8), "Bob")
	u, n, dID, dName, err = loadAdminProfileFromRedis(ctx, client, 8)
	if err != nil {
		t.Fatalf("deptless user should not error: %v", err)
	}
	if u != "bob" || n != "Bob" || dID != "" || dName != "" {
		t.Fatalf("deptless got (%q,%q,%q,%q)", u, n, dID, dName)
	}
}

func TestDataScope_CrossStackDeptIDParity(t *testing.T) {
	gin.SetMode(gin.TestMode)

	mr, err := miniredis.Run()
	if err != nil {
		t.Fatalf("miniredis: %v", err)
	}
	defer mr.Close()

	prevClient := rds.Client
	rds.Client = redis.NewClient(&redis.Options{Addr: mr.Addr()})
	defer func() {
		_ = rds.Client.Close()
		rds.Client = prevClient
	}()

	rolesJSON, _ := json.Marshal([]DataScopeRole{
		{RoleID: 2, RoleKey: "common", DataScope: "3"},
		{RoleID: 3, RoleKey: "sub", DataScope: "4"},
	})
	_ = mr.Set(rediskey.AdminRoles(42), string(rolesJSON))

	cases := []struct {
		name      string
		deptRaw   string
		userAlias string
		wantScope string
	}{
		{"missing_dept", "", "user", "(user.user_id = 42 OR user.user_id = 42)"},
		{"whitespace_dept", "   ", "user", "(user.user_id = 42 OR user.user_id = 42)"},
		{"zero_dept", "0", "user", "(user.user_id = 42 OR user.user_id = 42)"},
		{"negative_dept", "-3", "user", "(user.user_id = 42 OR user.user_id = 42)"},
		{"non_numeric_dept", "abc", "user", "(user.user_id = 42 OR user.user_id = 42)"},
		{"valid_dept", "15", "user", "(dept.dept_id = 15 OR dept.dept_id IN (SELECT dept_id FROM sys_dept WHERE concat('.',mpath) LIKE '%.15.%'))"},
		{"fail_closed_no_user_alias", "", "", "(1 = 0)"},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			var gotScope string
			r := gin.New()
			r.GET("/test", func(c *gin.Context) {
				c.Set(CtxUserID, 42)
				c.Set(CtxDeptID, tc.deptRaw)
				c.Next()
			}, DataScope("dept", tc.userAlias), func(c *gin.Context) {
				v, _ := c.Get(CtxDataScope)
				gotScope, _ = v.(string)
				c.Status(http.StatusOK)
			})
			w := httptest.NewRecorder()
			r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/test", nil))
			if w.Code != http.StatusOK {
				t.Fatalf("status=%d", w.Code)
			}
			if gotScope != tc.wantScope {
				t.Fatalf("got %q, want %q", gotScope, tc.wantScope)
			}
		})
	}
}

// 对比旧实现（4 次串行 GET）与优化后（单次 MGET 1 RTT）的真实延迟与分配开销
func loadAdminProfileSerialLegacy(ctx context.Context, client redis.Cmdable, userID int) (string, string, string, string, error) {
	u, err := client.Get(ctx, rediskey.AdminName(userID)).Result()
	if err != nil && err != redis.Nil {
		return "", "", "", "", err
	}
	n, err := client.Get(ctx, rediskey.AdminNickName(userID)).Result()
	if err != nil && err != redis.Nil {
		return "", "", "", "", err
	}
	dID, err := client.Get(ctx, rediskey.AdminDeptID(userID)).Result()
	if err != nil && err != redis.Nil {
		return "", "", "", "", err
	}
	dName, err := client.Get(ctx, rediskey.AdminDeptName(userID)).Result()
	if err != nil && err != redis.Nil {
		return "", "", "", "", err
	}
	return u, n, dID, dName, nil
}

func BenchmarkLoadAdminProfile_Serial4Gets(b *testing.B) {
	mr, err := miniredis.Run()
	if err != nil {
		b.Fatal(err)
	}
	defer mr.Close()
	client := redis.NewClient(&redis.Options{Addr: mr.Addr()})
	defer client.Close()

	_ = mr.Set(rediskey.AdminName(1), "admin")
	_ = mr.Set(rediskey.AdminNickName(1), "Admin")
	_ = mr.Set(rediskey.AdminDeptID(1), "100")
	_ = mr.Set(rediskey.AdminDeptName(1), "HQ")

	ctx := context.Background()
	b.ReportAllocs()
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		if _, _, _, _, err := loadAdminProfileSerialLegacy(ctx, client, 1); err != nil {
			b.Fatal(err)
		}
	}
}

func BenchmarkLoadAdminProfile_MGet1RTT(b *testing.B) {
	mr, err := miniredis.Run()
	if err != nil {
		b.Fatal(err)
	}
	defer mr.Close()
	client := redis.NewClient(&redis.Options{Addr: mr.Addr()})
	defer client.Close()

	_ = mr.Set(rediskey.AdminName(1), "admin")
	_ = mr.Set(rediskey.AdminNickName(1), "Admin")
	_ = mr.Set(rediskey.AdminDeptID(1), "100")
	_ = mr.Set(rediskey.AdminDeptName(1), "HQ")

	ctx := context.Background()
	b.ReportAllocs()
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		if _, _, _, _, err := loadAdminProfileFromRedis(ctx, client, 1); err != nil {
			b.Fatal(err)
		}
	}
}
