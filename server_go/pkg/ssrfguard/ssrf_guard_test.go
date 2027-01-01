package ssrfguard

import (
	"context"
	"testing"
	"time"
)

func TestIsBlockedIPAndHostname(t *testing.T) {
	blockedIPs := []string{
		"0.0.0.0",
		"10.0.0.1",
		"100.64.0.1",
		"127.0.0.1",
		"169.254.169.254",
		"172.16.0.1",
		"172.31.255.254",
		"192.168.1.1",
		"224.0.0.1",
		"240.0.0.1",
		"::",
		"::1",
		"fe80::1",
		"fe80::1%eth0",
		"fc00::1",
		"fd00:ec2::254",
		"::ffff:127.0.0.1",
		"::ffff:169.254.169.254",
		"64:ff9b::169.254.169.254",
	}
	for _, ip := range blockedIPs {
		if !IsBlockedIP(ip) {
			t.Fatalf("expected IP %q to be blocked", ip)
		}
	}

	publicIPs := []string{"1.1.1.1", "8.8.8.8", "93.184.216.34", "2606:4700:4700::1111"}
	for _, ip := range publicIPs {
		if IsBlockedIP(ip) {
			t.Fatalf("expected public IP %q to be allowed", ip)
		}
	}

	blockedHosts := []string{
		"", "localhost", "a.localhost", "svc.local", "metadata.google.internal",
		"[::1]", "[fd00:ec2::254]", "example.com@127.0.0.1", "example.com/path",
	}
	for _, h := range blockedHosts {
		if !IsBlockedHostname(h) {
			t.Fatalf("expected hostname %q to be blocked", h)
		}
	}
}

func TestValidateURLBlocksSchemesAndInternalTargets(t *testing.T) {
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()

	for _, u := range []string{
		"file:///etc/passwd",
		"gopher://127.0.0.1:6379/_INFO",
		"http://127.0.0.1/admin",
		"http://169.254.169.254/latest/meta-data/",
		"http://[fd00:ec2::254]/latest/meta-data/",
		"http://[::ffff:127.0.0.1]/",
		"http://localhost:8080/",
	} {
		_, _, err := ValidateURL(ctx, u)
		if !IsBlocked(err) {
			t.Fatalf("expected URL %q to be SSRF blocked, got err=%v", u, err)
		}
	}

	// 公网 IP 字面量应通过校验（不触发 DNS）
	if _, addrs, err := ValidateURL(ctx, "https://1.1.1.1/"); err != nil || len(addrs) != 1 {
		t.Fatalf("expected public IP URL to pass, addrs=%v err=%v", addrs, err)
	}
}
