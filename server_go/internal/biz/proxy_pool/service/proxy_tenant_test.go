package proxyservice

import (
	"errors"
	"testing"

	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/config"
	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
)

func TestTenantRoutesRejectForeignMembersAndGroups(t *testing.T) {
	previous := config.C.App.TenantEnable
	config.C.App.TenantEnable = true
	t.Cleanup(func() { config.C.App.TenantEnable = previous })
	runtime := &ProxyRuntimeService{}
	runtime.storeGroupConfig(10, &groupConfigEntry{ID: 10, TenantID: 1, Status: 1})
	runtime.storeProxyConfig(11, &proxycore.ProxyStaticConfig{ID: 11, TenantID: 1, Status: 1, IsHealthy: true, BaseWeight: 10})
	runtime.storeProxyConfig(22, &proxycore.ProxyStaticConfig{ID: 22, TenantID: 2, Status: 1, IsHealthy: true, BaseWeight: 100})
	// 模拟共享缓存遗留/脏关联，外租户的大权重不得污染本租户采样表。
	runtime.groupProxyIDs.Store(10, map[int]bool{11: true, 22: true})
	runtime.rebuildFallbackTable()
	runtime.rebuildContextRouteEntry(10, "login")
	for _, context := range []string{"missing-context", "login"} {
		proxies := runtime.GetAvailableProxies(1, 10, context)
		if len(proxies) != 1 || proxies[0].ID != 11 {
			t.Fatalf("foreign route candidate: %v", proxies)
		}
		entry := runtime.routeForTenant(1, 10, context)
		if entry == nil || len(entry.Proxies) != 1 {
			t.Fatalf("foreign weight in sampling table: %+v", entry)
		}
		if runtime.routeForTenant(2, 10, context) != nil {
			t.Fatal("foreign group became accessible")
		}
	}
	if proxies := runtime.GetAvailableProxies(2, 0, "login"); len(proxies) != 1 || proxies[0].ID != 22 {
		t.Fatalf("no-group isolation: %v", proxies)
	}
	if runtime.GetProxy(1, 22, "login") != nil {
		t.Fatal("foreign direct proxy became accessible")
	}
	runtime.deleteProxyConfig(11)
	runtime.rebuildFallbackEntryForGroup(10)
	if runtime.routeForTenant(1, 10, "missing-context") != nil {
		t.Fatal("deleted proxy retained in fallback")
	}
}

func TestConfigQueryUsesEffectiveTenantAndTransport(t *testing.T) {
	db, err := gorm.Open(mysql.New(mysql.Config{DSN: "unused:unused@tcp(127.0.0.1:1)/unused", SkipInitializeWithVersion: true}), &gorm.Config{DryRun: true, DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	previous := config.C.App.TenantEnable
	t.Cleanup(func() { config.C.App.TenantEnable = previous })
	owner := 7
	pool := NewProxyPoolService(db).ForTenant(&owner)
	for _, enabled := range []bool{true, false} {
		config.C.App.TenantEnable = enabled
		expected := 0
		if enabled {
			expected = 7
		}
		var row proxymodel.ProxyConfig
		stmt := pool.ConfigQuery().Where("config_key = ?", "transport").First(&row).Statement
		if len(stmt.Vars) < 1 || stmt.Vars[0] != expected {
			t.Fatalf("config owner enabled=%t SQL=%s args=%v", enabled, stmt.SQL.String(), stmt.Vars)
		}
		runtime := &ProxyRuntimeService{}
		systemConnections, tenantConnections := 1, 7
		runtime.tenantTransportConfigs.Store(0, &proxycore.TransportConfig{Connections: &systemConnections})
		runtime.tenantTransportConfigs.Store(7, &proxycore.TransportConfig{Connections: &tenantConnections})
		transport, err := runtime.ResolveTransportConfig(7, 0, 0)
		if err != nil {
			t.Fatal(err)
		}
		if transport.Connections == nil || *transport.Connections != map[bool]int{true: 7, false: 1}[enabled] {
			t.Fatalf("wrong effective transport: %+v", transport)
		}
	}
}

func TestForeignTaskCannotBeStopped(t *testing.T) {
	cancelled := false
	manager := &StressTaskManager{tasks: map[string]*StressTask{"owned": {ID: "owned", TenantID: 2, status: "running", cancel: func() { cancelled = true }}}}
	if err := manager.StopTask(1, "owned"); !errors.Is(err, gorm.ErrRecordNotFound) {
		t.Fatalf("foreign task result: %v", err)
	}
	if cancelled {
		t.Fatal("foreign task cancellation reached")
	}
	if tasks := manager.ListRunningTasks(1); len(tasks) != 0 {
		t.Fatalf("foreign tasks leaked: %v", tasks)
	}
	if err := manager.StopTask(2, "owned"); err != nil || !cancelled {
		t.Fatalf("owner cancellation: %v", err)
	}
}
