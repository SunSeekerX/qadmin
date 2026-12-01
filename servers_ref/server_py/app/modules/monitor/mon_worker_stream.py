import asyncio
import json
import time

from fastapi import Request
from fastapi.responses import StreamingResponse

from app.common.deps import get_current_user, require_perm
from app.core.response import ApiException
from app.core.security import parse_token
from app.db.session import SessionFactory
from app.log import get_logger
from app.modules.monitor import mon_worker_service

logger = get_logger("WorkerStream")
worker_permission = require_perm("monitor:resource:list")


async def authorize(request: Request) -> None:
    async with SessionFactory() as session:
        user = await get_current_user(request, session)
        try:
            await worker_permission(user)
        except ApiException as error:
            if error.code == 500:
                raise ApiException(error.msg, 403) from error
            raise


class WorkerFeed:
    def __init__(self):
        self.subscribers: set[asyncio.Queue] = set()
        self.latest: str | None = None
        self.task: asyncio.Task | None = None

    def subscribe(self) -> asyncio.Queue:
        queue = asyncio.Queue(maxsize=1)
        self.subscribers.add(queue)
        if self.latest is not None:
            queue.put_nowait(self.latest)
        if self.task is None:
            self.task = asyncio.create_task(self.sample(), name="worker_stream_feed")
        return queue

    async def unsubscribe(self, queue: asyncio.Queue) -> None:
        self.subscribers.discard(queue)
        if not self.subscribers:
            await self.stop()

    async def stop(self) -> None:
        task, self.task = self.task, None
        self.latest = None
        for queue in self.subscribers:
            if queue.full():
                queue.get_nowait()
            queue.put_nowait(None)
        self.subscribers.clear()
        if task:
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass

    async def sample(self) -> None:
        try:
            while self.subscribers:
                cluster = await mon_worker_service.get_all_worker_metrics()
                payload = json.dumps({"cluster": cluster}, ensure_ascii=False, separators=(",", ":"), sort_keys=True)
                if payload != self.latest:
                    self.latest = payload
                    for queue in self.subscribers:
                        if queue.full():
                            queue.get_nowait()
                        queue.put_nowait(payload)
                await asyncio.sleep(5)
        except asyncio.CancelledError:
            raise
        except Exception:
            logger.exception("Worker snapshot read failed")
            self.latest = None
            self.task = None
            for queue in self.subscribers:
                if queue.full():
                    queue.get_nowait()
                queue.put_nowait(None)


feed = WorkerFeed()


class WorkerStreamResponse(StreamingResponse):
    async def __call__(self, scope, receive, send):
        async def bounded_send(message):
            async with asyncio.timeout(30):
                await send(message)

        try:
            await super().__call__(scope, receive, bounded_send)
        finally:
            await self.body_iterator.aclose()


async def events(request: Request, expires_at: float):
    queue = feed.subscribe()
    previous = None
    try:
        while True:
            remaining = expires_at - time.time()
            if remaining <= 0:
                return
            try:
                payload = await asyncio.wait_for(queue.get(), min(15, remaining))
                if payload is None:
                    return
            except asyncio.TimeoutError:
                payload = None
            if time.time() >= expires_at:
                return
            try:
                await authorize(request)
            except Exception:
                return
            if payload is None:
                yield ": heartbeat\n\n"
            elif payload != previous:
                event = "snapshot" if previous is None else "patch"
                yield f"event: {event}\ndata: {payload}\n\n"
                previous = payload
    finally:
        await feed.unsubscribe(queue)


async def worker_stream(request: Request) -> StreamingResponse:
    await authorize(request)
    token = request.headers["authorization"][7:]
    claims = parse_token(token)
    return WorkerStreamResponse(events(request, float(claims["exp"])), media_type="text/event-stream", headers={
        "Cache-Control": "no-cache, no-transform",
        "X-Accel-Buffering": "no",
    })
