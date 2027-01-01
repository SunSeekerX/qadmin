package service

import (
	"fmt"
	"math/rand"
	"reflect"
	"sort"
	"testing"

	"server_go/internal/base/dto"
)

func TestIsPlatformSuperAdmin(t *testing.T) {
	cases := []struct {
		name         string
		userTenantID int
		roles        []dto.RoleObj
		want         bool
	}{
		{
			name:         "tenant0 user with tenant0 admin role",
			userTenantID: 0,
			roles:        []dto.RoleObj{{RoleID: 1, RoleKey: "admin", TenantID: 0}},
			want:         true,
		},
		{
			name:         "non-zero tenant user with own admin role denied",
			userTenantID: 2,
			roles:        []dto.RoleObj{{RoleID: 9, RoleKey: "admin", TenantID: 2}},
			want:         false,
		},
		{
			name:         "tenant0 user with non-zero tenant admin role denied",
			userTenantID: 0,
			roles:        []dto.RoleObj{{RoleID: 9, RoleKey: "admin", TenantID: 2}},
			want:         false,
		},
		{
			name:         "non-zero tenant user with tenant0 admin role denied",
			userTenantID: 2,
			roles:        []dto.RoleObj{{RoleID: 1, RoleKey: "admin", TenantID: 0}},
			want:         false,
		},
	}
	for _, tc := range cases {
		if got := isPlatformSuperAdmin(tc.userTenantID, tc.roles); got != tc.want {
			t.Fatalf("%s: got %v, want %v", tc.name, got, tc.want)
		}
	}
}

func strPtr(s string) *string { return &s }
func intPtr(i int) *int       { return &i }

func TestFilterEnabledMenuPermissions_DisabledNodeAndAncestors(t *testing.T) {
	menus := []menuPermRow{
		// 停用目录 10 -> 启用菜单 11 -> 启用按钮 12（按钮权限不得泄漏）
		{MenuID: 10, ParentID: nil, Status: "1", Perms: nil},
		{MenuID: 11, ParentID: intPtr(10), Status: "0", Perms: strPtr("sys:dir:view")},
		{MenuID: 12, ParentID: intPtr(11), Status: "0", Perms: strPtr("sys:user:remove")},
		// 启用目录 20 -> 启用菜单 21 -> 停用按钮 22（停用叶节点不得泄漏）+ 启用按钮 23（允许）
		{MenuID: 20, ParentID: nil, Status: "0", Perms: nil},
		{MenuID: 21, ParentID: intPtr(20), Status: "0", Perms: strPtr("sys:post:list")},
		{MenuID: 22, ParentID: intPtr(21), Status: "1", Perms: strPtr("sys:post:remove")},
		{MenuID: 23, ParentID: intPtr(21), Status: "0", Perms: strPtr("sys:post:add")},
		// 重复权限去重
		{MenuID: 24, ParentID: intPtr(21), Status: "0", Perms: strPtr("sys:post:add")},
	}

	got := filterEnabledMenuPermissions(menus)
	sort.Strings(got)
	want := []string{"sys:post:add", "sys:post:list"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("got %v, want %v", got, want)
	}
}

// 属性测试：对 200 棵随机菜单树验证"任一节点或任一祖先 status != '0' 时，其 perms 绝不出现在结果中"
func TestFilterEnabledMenuPermissions_Property(t *testing.T) {
	rng := rand.New(rand.NewSource(20270101))
	for trial := 0; trial < 200; trial++ {
		n := 5 + rng.Intn(40)
		menus := make([]menuPermRow, 0, n)
		parentOf := make(map[int]int, n)
		statusOf := make(map[int]string, n)
		for id := 1; id <= n; id++ {
			var pid *int
			if id > 1 && rng.Intn(4) > 0 {
				p := 1 + rng.Intn(id-1)
				pid = &p
				parentOf[id] = p
			}
			st := "0"
			if rng.Intn(4) == 0 {
				st = "1"
			}
			statusOf[id] = st
			var perms *string
			if rng.Intn(2) == 0 {
				p := fmt.Sprintf("perm:t%d:m%d", trial, id)
				perms = &p
			}
			menus = append(menus, menuPermRow{
				MenuID:   id,
				ParentID: pid,
				Status:   st,
				Perms:    perms,
			})
		}

		got := filterEnabledMenuPermissions(menus)
		gotSet := make(map[string]bool, len(got))
		for _, p := range got {
			gotSet[p] = true
		}

		for _, m := range menus {
			if m.Perms == nil || *m.Perms == "" {
				continue
			}
			disabled := false
			cur := m.MenuID
			for cur != 0 {
				if statusOf[cur] != "0" {
					disabled = true
					break
				}
				cur = parentOf[cur]
			}
			if disabled && gotSet[*m.Perms] {
				t.Fatalf("trial=%d menu=%d leaked disabled permission %s", trial, m.MenuID, *m.Perms)
			}
			if !disabled && !gotSet[*m.Perms] {
				t.Fatalf("trial=%d menu=%d missing enabled permission %s", trial, m.MenuID, *m.Perms)
			}
		}
	}
}
