import asyncio
import json
import os
import time
import unittest
from contextlib import asynccontextmanager
from unittest.mock import AsyncMock, patch

for name, value in {
    "APP_ENV": "test", "SERVER_PORT": "0", "API_GLOBAL_PREFIX": "/api-py", "IS_OPEN_DOC": "false",
    "IS_DEMO_ENV": "false", "TENANT_ENABLE": "false", "TOKEN_PERIOD": "3600", "JWT_SECRET": "isolated-worker-stream-test",
    "DB_HOST": "127.0.0.1", "DB_PORT": "1", "DB_DATABASE": "worker_test", "DB_USER": "fixture", "DB_PASSWORD": "fixture",
    "DB_POOL_SIZE": "2", "DB_MAX_OVERFLOW": "1", "DB_ECHO": "false", "REDIS_HOST": "127.0.0.1",
    "REDIS_PORT": "1", "REDIS_DB": "0", "REDIS_PASSWORD": "", "UPLOAD_PATH": ".agent_tmp/uploads",
}.items():
    os.environ[name] = value

from starlette.requests import Request
from starlette.requests import ClientDisconnect

from app.common import deps
from app.core.response import ApiException
from app.modules.monitor import mon_worker_router
from app.modules.monitor import mon_worker_stream as stream


class WorkerStreamTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.feed = stream.WorkerFeed()
        self.feed_patch = patch.object(stream, "feed", self.feed)
        self.feed_patch.start()
        self.request = Request({"type": "http", "headers": [(b"authorization", b"Bearer fixture")]})

    async def asyncTearDown(self):
        await self.feed.stop()
        self.feed_patch.stop()

    async def test_shared_snapshot_coalesces_slow_subscribers_and_reconnects(self):
        cluster = {"workers": [{"id": "one"}], "metrics": {"one": {"rss": 1}}, "slots": {}}
        with patch.object(stream.mon_worker_service, "get_all_worker_metrics", AsyncMock(return_value=cluster)) as sample:
            first = self.feed.subscribe()
            second = self.feed.subscribe()
            initial = await asyncio.wait_for(first.get(), 1)
            self.assertEqual(json.loads(initial), {"cluster": cluster})
            self.assertEqual(await second.get(), initial)
            self.assertEqual(sample.await_count, 1)
            reconnect = self.feed.subscribe()
            self.assertEqual(await reconnect.get(), initial)
            self.assertEqual(sample.await_count, 1)
            await self.feed.unsubscribe(first)
            self.assertIsNotNone(self.feed.task)
            await self.feed.unsubscribe(second)
            await self.feed.unsubscribe(reconnect)
            self.assertIsNone(self.feed.task)
            self.assertIsNone(self.feed.latest)

    async def test_events_snapshot_patch_and_disconnect_cleanup(self):
        with patch.object(stream, "authorize", AsyncMock()), patch.object(stream.mon_worker_service, "get_all_worker_metrics", AsyncMock(return_value={"workers": [], "metrics": {}, "slots": {}})):
            events = stream.events(self.request, time.time() + 60)
            self.assertTrue((await anext(events)).startswith("event: snapshot\n"))
            queue = next(iter(self.feed.subscribers))
            queue.put_nowait('{"cluster":{"workers":[{"id":"new"}],"metrics":{},"slots":{}}}')
            self.assertTrue((await anext(events)).startswith("event: patch\n"))
            await events.aclose()
            self.assertFalse(self.feed.subscribers)
            self.assertIsNone(self.feed.task)

    async def test_revoked_or_logged_out_session_closes_before_next_frame(self):
        with patch.object(stream, "authorize", AsyncMock(side_effect=[None, ApiException("revoked", 403)])), patch.object(stream.mon_worker_service, "get_all_worker_metrics", AsyncMock(return_value={"workers": [], "metrics": {}, "slots": {}})):
            events = stream.events(self.request, time.time() + 60)
            await anext(events)
            next(iter(self.feed.subscribers)).put_nowait('{"cluster":{"workers":[{"id":"blocked"}]}}')
            with self.assertRaises(StopAsyncIteration):
                await anext(events)
            self.assertFalse(self.feed.subscribers)

    async def test_expired_session_does_not_subscribe_or_send(self):
        with patch.object(stream, "authorize", AsyncMock()) as authorize:
            events = stream.events(self.request, time.time() - 1)
            with self.assertRaises(StopAsyncIteration):
                await anext(events)
            authorize.assert_not_awaited()
            self.assertIsNone(self.feed.task)

    async def test_heartbeat_rechecks_authorization(self):
        with patch.object(stream, "authorize", AsyncMock()) as authorize, patch.object(stream.mon_worker_service, "get_all_worker_metrics", AsyncMock(return_value={"workers": [], "metrics": {}, "slots": {}})):
            events = stream.events(self.request, time.time() + 60)
            await anext(events)
            with patch.object(stream.asyncio, "wait_for", self.timeout):
                self.assertEqual(await anext(events), ": heartbeat\n\n")
            self.assertEqual(authorize.await_count, 2)
            await events.aclose()

    async def timeout(self, coroutine, timeout):
        coroutine.close()
        raise asyncio.TimeoutError

    async def test_permission_is_fresh_and_database_session_released(self):
        exits = []

        @asynccontextmanager
        async def session():
            try:
                yield object()
            finally:
                exits.append(True)

        with patch.object(stream, "SessionFactory", session), patch.object(stream, "get_current_user", AsyncMock(return_value={"userId": 7})), patch.object(deps.redis, "get", AsyncMock(side_effect=['["monitor:resource:list"]', '[]', '["*:*:*"]'])):
            await stream.authorize(self.request)
            with self.assertRaises(ApiException) as denied:
                await stream.authorize(self.request)
            self.assertEqual(denied.exception.code, 403)
            await stream.authorize(self.request)
        self.assertEqual(len(exits), 3)

    async def test_route_requires_session_before_sse_headers(self):
        route = next(route for route in mon_worker_router.router.routes if route.path == "/monitor/dashboard/worker-stream")
        with patch.object(stream, "authorize", AsyncMock(side_effect=ApiException("denied", 403))):
            with self.assertRaises(ApiException):
                await route.endpoint(self.request)
        self.assertFalse(self.feed.subscribers)

    async def test_real_streaming_response_headers_and_disconnected_send_release_feed(self):
        sent = []

        async def send(message):
            sent.append(message)
            if message["type"] == "http.response.body":
                raise OSError("client disconnected")

        with patch.object(stream, "authorize", AsyncMock()), patch.object(stream, "parse_token", return_value={"exp": time.time() + 60}), patch.object(stream.mon_worker_service, "get_all_worker_metrics", AsyncMock(return_value={"workers": [], "metrics": {}, "slots": {}})):
            response = await stream.worker_stream(self.request)
            with self.assertRaises(ClientDisconnect):
                await response({"type": "http", "asgi": {"spec_version": "2.4"}}, AsyncMock(), send)
        self.assertEqual(sent[0]["status"], 200)
        self.assertIn((b"content-type", b"text/event-stream; charset=utf-8"), sent[0]["headers"])
        self.assertTrue(sent[1]["body"].startswith(b"event: snapshot\n"))
        self.assertFalse(self.feed.subscribers)
        self.assertIsNone(self.feed.task)


if __name__ == "__main__":
    unittest.main()
