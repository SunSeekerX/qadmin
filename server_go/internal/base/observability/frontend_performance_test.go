package observability

import (
	"encoding/json"
	"math"
	"net/http/httptest"
	"os"
	"server_go/internal/base/middleware"
	"server_go/internal/base/tenant"
	"strings"
	"testing"
	"time"

	"github.com/gin-gonic/gin"
)

func frontendFixture() FrontendBatch {
	now := time.Now().UnixMilli()
	return FrontendBatch{Project: "qadmin", App: "admin", Environment: "production", Release: "v1", SessionID: "session-1", Events: []FrontendEvent{{ID: "vital-1", OccurredAt: now, UpdatedAt: now, Metric: "INP", Value: 450, SampleClass: "baseline", SampleRate: 1, Route: "/admin/accounts", Device: "desktop", Browser: "Chrome"}}}
}
func TestFrontendValidation(t *testing.T) {
	b := frontendFixture()
	if err := ValidateFrontendBatch(&b, time.Now()); err != nil {
		t.Fatal(err)
	}
	for name, change := range map[string]func(*FrontendBatch){
		"duplicate":   func(b *FrontendBatch) { b.Events = append(b.Events, b.Events[0]) },
		"route_query": func(b *FrontendBatch) { b.Events[0].Route = "/admin?token=secret" },
		"stale":       func(b *FrontendBatch) { b.Events[0].OccurredAt = time.Now().Add(-30 * 24 * time.Hour).UnixMilli() },
		"future":      func(b *FrontendBatch) { b.Events[0].UpdatedAt = time.Now().Add(2 * time.Minute).UnixMilli() },
		"negative":    func(b *FrontendBatch) { b.Events[0].Value = -1 },
		"nan":         func(b *FrontendBatch) { b.Events[0].Value = math.NaN() },
		"sampling":    func(b *FrontendBatch) { b.Events[0].SampleRate = 0 },
		"nested_metadata": func(b *FrontendBatch) {
			b.Events[0].Attribution = map[string]interface{}{"body": map[string]string{"secret": "text"}}
		},
		"unbounded": func(b *FrontendBatch) { b.Events = make([]FrontendEvent, 51) },
	} {
		t.Run(name, func(t *testing.T) {
			b := frontendFixture()
			change(&b)
			if ValidateFrontendBatch(&b, time.Now()) == nil {
				t.Fatal("invalid event accepted")
			}
		})
	}
}
func TestFrontendJSONRequiredFields(t *testing.T) {
	b := frontendFixture()
	encoded, _ := json.Marshal(b)
	var raw map[string]interface{}
	if err := json.Unmarshal(encoded, &raw); err != nil {
		t.Fatal(err)
	}
	event := raw["events"].([]interface{})[0].(map[string]interface{})
	delete(event, "value")
	encoded, _ = json.Marshal(raw)
	if json.Unmarshal(encoded, &b) == nil {
		t.Fatal("missing value accepted as zero")
	}
	event["value"] = nil
	encoded, _ = json.Marshal(raw)
	if json.Unmarshal(encoded, &b) == nil {
		t.Fatal("null value accepted as zero")
	}
	var c FrontendConfig
	if json.Unmarshal([]byte(`{"projects":[],"alerts":{}}`), &c) == nil {
		t.Fatal("missing config enabled accepted")
	}
}
func TestFrontendOrigins(t *testing.T) {
	c := DefaultFrontendConfig()
	for _, test := range []struct {
		origin, own string
		want        bool
	}{{"https://local.test", "https://local.test", true}, {"https://LOCAL.test:443", "https://local.test", true}, {"https://evil.test", "https://local.test", false}, {"null", "https://local.test", false}, {"", "https://local.test", false}, {"https://local.test/path", "https://local.test", false}} {
		if got := FrontendOriginAllowed(c, "qadmin", test.origin, test.own); got != test.want {
			t.Fatalf("%s got %v", test.origin, got)
		}
	}
	c.Projects[0].Origins = []string{"https://external.test"}
	if !FrontendOriginAllowed(c, "qadmin", "https://external.test", "https://local.test") || FrontendOriginAllowed(c, "qadmin", "https://local.test", "https://local.test") {
		t.Fatal("explicit origins must replace self default")
	}
}
func TestFrontendHistogramMerge(t *testing.T) {
	bin := func(v float64) float64 {
		if v == 0 {
			return 0
		}
		return 1 + math.Floor(math.Log1p(v)/math.Log(1.01))
	}
	// Merging populations of very different sizes must not average their percentiles.
	hist := frontendHistogram{{bin(10), 99}, {bin(1000), 1}}
	p := frontendHistogramQuantile(hist, 0.95, 1000, "INP")
	if p < 10 || p > 10.55 {
		t.Fatalf("population percentile %f", p)
	}
	if p := frontendHistogramQuantile(frontendHistogram{{bin(100), 1}}, 0.75, 0.1, "CLS"); p != 0.1 {
		t.Fatalf("CLS scaling/cap: %f", p)
	}
	if frontendHistogramQuantile(frontendHistogram{{0, 20}}, 0.75, 0, "INP") != 0 {
		t.Fatal("zero bin")
	}
}

func TestFrontendSharedHistogramFixtures(t *testing.T) {
	data, err := os.ReadFile("../../../../tests/fixtures/frontend_observability/histogram.json")
	if err != nil {
		t.Fatal(err)
	}
	var fixture struct {
		Cases []struct {
			Name, Metric       string
			Values             []struct{ Value, Count float64 }
			Fraction, Min, Max float64
		}
	}
	if err = json.Unmarshal(data, &fixture); err != nil {
		t.Fatal(err)
	}
	for _, test := range fixture.Cases {
		t.Run(test.Name, func(t *testing.T) {
			hist := frontendHistogram{}
			maximum := 0.0
			scale := 1.0
			if test.Metric == "CLS" {
				scale = 1000
			}
			for _, v := range test.Values {
				bucket := 0.0
				if v.Value > 0 {
					bucket = 1 + math.Floor(math.Log1p(v.Value*scale)/math.Log(1.01))
				}
				hist = append(hist, [2]float64{bucket, v.Count})
				maximum = math.Max(maximum, v.Value)
			}
			got := frontendHistogramQuantile(hist, test.Fraction, maximum, test.Metric)
			if got < test.Min || got > test.Max {
				t.Fatalf("%g outside [%g,%g]", got, test.Min, test.Max)
			}
		})
	}
}

func TestFrontendQueryBounds(t *testing.T) {
	gin.SetMode(gin.TestMode)
	for _, path := range []string{"/?limit=1001", "/?hours=4321", "/?page=10001", "/?device=bogus", "/?action=bad%20action", "/?order=DROP"} {
		c, _ := gin.CreateTestContext(httptest.NewRecorder())
		c.Request = httptest.NewRequest("GET", path, nil)
		if _, err := frontendParseQuery(c); err == nil {
			t.Fatalf("accepted %s", path)
		}
	}
	q := FrontendQuery{Project: "qadmin", Environment: "production", Action: "search"}
	args := []interface{}{}
	where := frontendFilters(q, &args)
	if !strings.Contains(where, "`action`=@action") || len(args) != 3 {
		t.Fatal(where)
	}
}

func TestFrontendPlatformBoundary(t *testing.T) {
	gin.SetMode(gin.TestMode)
	for _, id := range []int{0, 9} {
		router := gin.New()
		router.Use(func(c *gin.Context) {
			c.Set(middleware.CtxTenantID, id)
			c.Set(middleware.CtxUserID, 1)
			c.Set("permissions", []string{"*:*:*"})
		})
		router.GET("/summary", tenant.TenantIgnore(), tenant.PlatformAdminGuard(), func(c *gin.Context) { c.Status(204) })
		response := httptest.NewRecorder()
		router.ServeHTTP(response, httptest.NewRequest("GET", "/summary", nil))
		want := 204
		if id != 0 {
			want = 403
		}
		if response.Code != want {
			t.Fatalf("tenant %d got %d", id, response.Code)
		}
	}
}
