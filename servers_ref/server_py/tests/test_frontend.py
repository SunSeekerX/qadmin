import hashlib
import json
import math
import os
import unittest
from pathlib import Path
from unittest.mock import patch

# Local pure/HTTP tests never connect these loopback placeholders.
for key, value in {
    "APP_ENV": "test",
    "SERVER_PORT": "0",
    "API_GLOBAL_PREFIX": "/api-py",
    "IS_OPEN_DOC": "false",
    "IS_DEMO_ENV": "false",
    "TENANT_ENABLE": "true",
    "TOKEN_PERIOD": "3600",
    "JWT_SECRET": "frontend-isolated-tests-only",
    "DB_HOST": "127.0.0.1",
    "DB_PORT": "1",
    "DB_DATABASE": "frontend_test",
    "DB_USER": "fixture",
    "DB_PASSWORD": "fixture",
    "DB_POOL_SIZE": "2",
    "DB_MAX_OVERFLOW": "1",
    "DB_ECHO": "false",
    "REDIS_HOST": "127.0.0.1",
    "REDIS_PORT": "1",
    "REDIS_DB": "0",
    "REDIS_PASSWORD": "",
    "UPLOAD_PATH": ".agent_tmp/uploads",
}.items():
    os.environ.setdefault(key, value)

import httpx
from fastapi import FastAPI
from fastapi.responses import JSONResponse

from app.common.deps import get_current_user
from app.core.response import ApiException
from app.modules.monitor import frontend_router
from app.modules.monitor import frontend_rules as rules
from app.modules.monitor.frontend_service import FrontendService, alert_signature, canonical_number, hist_quantile

NOW = 1793620800000
FIXTURES = Path(__file__).resolve().parents[3] / "tests/fixtures/frontend_observability"


def fixture(name):
    return json.loads((FIXTURES / name).read_text(encoding="utf-8"))


def sample():
    return {
        "project": "qadmin",
        "app": "admin",
        "environment": "production",
        "release": "test",
        "sessionId": "s1",
        "events": [
            {
                "id": "e1",
                "occurredAt": NOW,
                "updatedAt": NOW,
                "metric": "INP",
                "value": 300,
                "sampleClass": "baseline",
                "sampleRate": 1,
                "route": "/test",
                "device": "desktop",
                "browser": "Chrome",
            }
        ],
    }


class Rules(unittest.TestCase):
    def test_shared_wire_defaults_and_required_types(self):
        results = []
        for case in fixture("wire.json")["cases"]:
            with self.subTest(case=case["name"]):
                value = sample()
                value["events"][0].update(case["event"])
                result = rules.batch(value, NOW)["events"][0]
                self.assertNotIn("unknownField", result)
                for key, expected in case["event"].items():
                    if key != "unknownField" and expected is not None:
                        self.assertEqual(result[key], expected)
                results.append(result)
        self.assertEqual(results[0], results[1])
        for key, expected in {
            "action": "",
            "pageSize": 0,
            "status": 0,
            "requestId": "",
            "traceId": "",
            "durationParts": {},
            "attribution": {},
            "capabilities": [],
        }.items():
            self.assertEqual(results[0][key], expected)
            with self.subTest(optional_false=key):
                value = sample()
                value["events"][0][key] = False
                with self.assertRaises((ValueError, TypeError)):
                    rules.batch(value, NOW)
        for key in sample()["events"][0]:
            with self.subTest(required_null=key):
                value = sample()
                value["events"][0][key] = None
                with self.assertRaises((ValueError, TypeError)):
                    rules.batch(value, NOW)
        for key in ("project", "app", "environment", "sessionId", "release", "events"):
            with self.subTest(required_envelope_null=key):
                value = sample()
                value[key] = None
                with self.assertRaises((ValueError, TypeError)):
                    rules.batch(value, NOW)

    def test_shared_canonical_numbers_and_signature(self):
        values = fixture("canonical_numbers.json")
        for case in values["cases"]:
            with self.subTest(case=case["name"]):
                self.assertEqual(canonical_number(case["input"]), case["canonical"])
        case = values["signatureCase"]
        signature = alert_signature(rules.config(case["config"]))
        self.assertEqual(signature, case["expectedSignature"])
        self.assertEqual(hashlib.sha256(signature.encode()).hexdigest(), case["expectedSha256"])

    def test_batch_bounds(self):
        self.assertEqual(rules.batch(sample(), NOW)["events"][0]["pageSize"], 0)
        for fields in (
            {"sampleRate": 0},
            {"value": True},
            {"value": float("nan")},
            {"device": ["desktop"]},
            {"sampleClass": ["baseline"]},
            {"route": "/x?token=s"},
            {"updatedAt": NOW - 1},
            {"attribution": {"x": {"nested": 1}}},
        ):
            s = sample()
            s["events"][0].update(fields)
            with self.assertRaises((ValueError, TypeError)):
                rules.batch(s, NOW)
        s = sample()
        s["events"] *= 2
        with self.assertRaises(ValueError):
            rules.batch(s, NOW)

    def test_config_and_origin(self):
        c = rules.config(rules.default_config())
        self.assertTrue(rules.allowed(c, "qadmin", "https://LOCAL.test:443", "https://local.test"))
        for origin in ("", "null", "https://evil.test", "https://local.test/path"):
            self.assertFalse(rules.allowed(c, "qadmin", origin, "https://local.test"))
        c["alerts"]["thresholds"] = {}
        self.assertEqual(rules.config(c)["alerts"]["thresholds"], {})

    def test_query(self):
        self.assertEqual(rules.query({"limit": "1000", "pageSize": "500"})["pageSize"], 500)
        for q in (
            {"limit": "1001"},
            {"page": "0"},
            {"hours": "4321"},
            {"order": "DROP"},
            {"pageSize": "NaN"},
            {"pageSize": "2.1"},
        ):
            with self.assertRaises(ValueError):
                rules.query(q)

    def test_histograms(self):
        for case in fixture("histogram.json")["cases"]:
            scale = 1000 if case["metric"] == "CLS" else 1
            hist = [
                (
                    0 if row["value"] == 0 else 1 + math.floor(math.log1p(row["value"] * scale) / math.log(1.01)),
                    row["count"],
                )
                for row in case["values"]
            ]
            got = hist_quantile(hist, max(v["value"] for v in case["values"]), case["metric"], case["fraction"])
            self.assertGreaterEqual(got, case["min"])
            self.assertLessEqual(got, case["max"])


class HTTP(unittest.IsolatedAsyncioTestCase):
    async def test_shared_alert_round_skips_already_published_revision(self):
        from app.core.redis_keys import FrontendKeys as K

        case = fixture("canonical_numbers.json")["signatureCase"]
        conf = rules.config(case["config"])
        reads = []

        class Cache:
            async def get(self, key):
                reads.append(key)
                return case["dataRevision"] if key == K.revision else case["expectedDataRound"]

        service = FrontendService(cache=Cache())

        async def config():
            return conf

        service.get_config = config
        with patch("app.modules.monitor.frontend_service.time.time", return_value=case["windowIndex"] * 900):
            await service.publish_alerts("fixture-lease")
        self.assertEqual(reads, [K.revision, K.alert_round])

    async def test_disabled_maintenance_does_not_start_background_task(self):
        from app.core.config import settings

        previous = settings.disable_cron
        service = FrontendService()
        try:
            settings.disable_cron = True
            await service.start()
            self.assertIsNone(service.task)
        finally:
            settings.disable_cron = previous

    async def test_failed_hour_is_retained_and_next_hour_can_progress(self):
        import time

        from app.core.redis_keys import FrontendKeys as K

        first = str(int(time.time() // 3600) * 3600)
        second = str(int(first) - 3600)

        class Store:
            def __init__(self):
                self.retry = {}
                self.errors = {}
                self.pending = [(first, 10), (second, 11)]
                self.cleaned = []

            async def zrange(self, key, *args, **kwargs):
                return self.pending if key == K.dirty else list(self.retry.items())

            async def hkeys(self, key):
                return list(self.errors)

            async def zadd(self, key, values):
                self.retry.update(values)

            async def hset(self, key, field, val):
                self.errors[field] = val

            async def expire(self, *args):
                pass

            async def zrem(self, key, field):
                self.retry.pop(field, None)

            async def hdel(self, key, *fields):
                for field in fields:
                    self.errors.pop(field, None)

            async def eval(self, _script, _keys, _key, hour, _revision):
                self.cleaned.append(hour)

        class CH:
            def __init__(self):
                self.inserts = []

            async def query(self, sql, params):
                if params["hour"] == int(first):
                    raise RuntimeError("poison hour")
                return []

            async def insert(self, table, rows):
                self.inserts.append((table, rows))

        cache = Store()
        ch = CH()
        service = FrontendService(cache=cache, clickhouse=ch)
        with self.assertRaisesRegex(RuntimeError, "poison"):
            await service.rebuild_hour()
        self.assertIn(first, cache.errors)
        self.assertIn(first, cache.retry)
        self.assertEqual(ch.inserts, [])
        await service.rebuild_hour()
        self.assertEqual(cache.cleaned, [second])
        self.assertEqual(ch.inserts[-1][0], "mon_frontend_hour_commit")

    async def test_summary_uses_latest_commits_native_histograms_and_reports_nulls(self):
        statements = []

        class CH:
            async def query(self, sql, params):
                statements.append(sql)
                if "count() AS total" in sql:
                    return [{"total": "1"}]
                return [{"metric": "INP", "count": "3", "errorCount": "0", "pageSize": 100, "p75": 105, "p95": 105}]

        class Cache:
            async def zcard(self, *args):
                return 2

            async def hgetall(self, *args):
                return {}

        service = FrontendService(cache=Cache(), clickhouse=CH())

        async def config(*args):
            return rules.default_config()

        async def alerts(*args):
            return []

        service.get_config = config
        service.alerts = alerts
        result = await service.summary(rules.query({}))
        self.assertIsNone(result["rows"][0]["errorCount"])
        self.assertIsNone(result["rows"][0]["errorRate"])
        self.assertEqual(result["capabilities"]["pendingHours"], 2)
        self.assertIn("mon_frontend_hourly AS h FINAL", statements[0])
        self.assertIn("mon_frontend_hour_commit FINAL", statements[0])
        self.assertIn("sumMap(buckets,counts)", statements[0])
        self.assertNotIn("avg(p", statements[0])

    async def test_real_asgi_boundary(self):
        app = FastAPI()
        app.include_router(frontend_router.router, prefix="/api-py")
        app.add_middleware(frontend_router.FrontendCollectorMiddleware, prefix="/api-py")

        @app.exception_handler(ApiException)
        async def error(_request, e):
            return JSONResponse(
                {"code": e.code, "msg": e.msg}, status_code=e.code if e.code in (400, 403, 413, 415, 429) else 401
            )

        user = {"userId": 1, "tenantId": 0}
        app.dependency_overrides[get_current_user] = lambda: user

        class FakeRedis:
            async def get(self, key):
                return '["observer"]' if ":role_keys:" in key else '["monitor:frontend:list"]'

            async def incr(self, key):
                return 1

            async def expire(self, *args):
                return True

        class FakeService:
            async def get_config(self, *args):
                return rules.default_config()

            async def ingest(self, value, origin, own):
                return {"accepted": len(rules.batch(value)["events"])}

            async def summary(self, q):
                return q

        from app.common import deps

        oldservice, oldredis = frontend_router.service, deps.redis
        frontend_router.service, deps.redis = FakeService(), FakeRedis()
        try:
            async with httpx.AsyncClient(
                transport=httpx.ASGITransport(app=app), base_url="http://collector.test"
            ) as client:
                headers = {"Origin": "http://collector.test"}
                preflight = await client.options("/api-py/monitor/frontend/events", headers=headers)
                self.assertEqual(preflight.status_code, 204)
                self.assertEqual(preflight.content, b"")
                self.assertEqual(
                    (
                        await client.options(
                            "/api-py/monitor/frontend/events", headers={"Origin": "https://other.test"}
                        )
                    ).status_code,
                    403,
                )
                self.assertEqual(
                    (await client.post("/api-py/monitor/frontend/events", headers=headers, content="x")).status_code,
                    415,
                )

                async def oversized():
                    yield b"x" * 40000
                    yield b"x" * 40000

                self.assertEqual(
                    (
                        await client.post(
                            "/api-py/monitor/frontend/events",
                            headers={**headers, "Content-Type": "application/json"},
                            content=oversized(),
                        )
                    ).status_code,
                    413,
                )
                self.assertEqual((await client.get("/api-py/monitor/frontend/summary?limit=1000")).status_code, 200)
                denied = await client.put("/api-py/monitor/frontend/config", json=rules.default_config())
                self.assertNotEqual(denied.json()["code"], 200)
                self.assertEqual((await client.get("/api-py/monitor/frontend/summary?limit=1001")).status_code, 400)
                user["tenantId"] = 9
                self.assertEqual((await client.get("/api-py/monitor/frontend/config")).status_code, 403)
        finally:
            frontend_router.service, deps.redis = oldservice, oldredis


if __name__ == "__main__":
    unittest.main()
