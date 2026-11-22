"""Native async storage and maintenance, same contract as Go/Nest/Rust."""

import asyncio
import hashlib
import json
import math
import time
import uuid
from datetime import UTC, datetime, timedelta
from decimal import Decimal

from sqlalchemy import JSON, DateTime, String, delete, func, select
from sqlalchemy.dialects.mysql import insert
from sqlalchemy.orm import Mapped, mapped_column

from app.core.config import settings
from app.core.redis_keys import FrontendKeys as K
from app.db.base import Base, BaseEntity
from app.db.session import SessionFactory
from app.infra import clickhouse as ch
from app.infra.redis import redis
from app.log import get_logger

from . import frontend_rules as rules

log = get_logger("frontend_performance")
RAW = "mon_frontend_event"
HOURLY = "mon_frontend_hourly"
COMMITS = "mon_frontend_hour_commit"
DIMS = ("project", "app", "environment", "release", "route", "action", "metric", "device", "browser", "page_size")
DIM = ",".join("`" + x + "`" for x in DIMS)
BUCKET = "if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))"
DIRTY = "local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision"
CLEAN = "local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0"
RELEASE = "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0"


class FrontendConfig(Base, BaseEntity):
    __tablename__ = "mon_frontend_config"
    id: Mapped[int] = mapped_column(primary_key=True, autoincrement=False)
    config: Mapped[dict] = mapped_column(JSON)


class FrontendAlert(Base):
    __tablename__ = "mon_frontend_alert"
    id: Mapped[str] = mapped_column(String(32), primary_key=True)
    state: Mapped[str] = mapped_column(String(16))
    payload: Mapped[dict] = mapped_column(JSON)
    updated_at: Mapped[datetime] = mapped_column(DateTime)


def utc():
    return datetime.now(UTC).replace(tzinfo=None)


def iso(epoch):
    return datetime.fromtimestamp(epoch, UTC).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def quantile_sql(f):
    b = f"histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*{f}),arrayCumSum(histogram.2)))]"
    return f"least(max,if({b}=0,0,(pow(1.01,{b})-1)/if(metric='CLS',1000,1)))"


PERCENTILES = ",".join(quantile_sql(v) + " AS " + n for v, n in ((0.5, "p50"), (0.75, "p75"), (0.95, "p95")))


def hist_quantile(hist, maximum, metric, f=0.75):
    total = sum(n for _, n in hist)
    seen = 0
    for bucket, n in sorted(hist):
        seen += n
        if seen >= math.ceil(total * f):
            return min(maximum, 0 if bucket == 0 else (1.01**bucket - 1) / (1000 if metric == "CLS" else 1))
    return 0


def canonical_number(value):
    return format(Decimal(str(value)).normalize(), "f")


def alert_signature(conf):
    a = conf["alerts"]
    return ";".join(
        [
            "true",
            str(a["windowMinutes"]),
            str(a["minSamples"]),
            str(a["consecutiveWindows"]),
            ",".join(k + "=" + canonical_number(v) for k, v in sorted(a["thresholds"].items())),
            ",".join(sorted(p["id"] for p in conf["projects"] if p["enabled"])),
        ]
    )


class FrontendService:
    def __init__(self, db=SessionFactory, cache=redis, clickhouse=ch):
        self.db, self.redis, self.ch = db, cache, clickhouse
        self.task = None
        self.cached = None
        self.config_at = 0
        self.config_generation = 0

    async def get_config(self, force=False):
        if not force and self.cached and time.monotonic() - self.config_at < 10:
            return self.cached
        generation = self.config_generation
        async with self.db() as db:
            row = await db.get(FrontendConfig, 1)
        result = rules.config(row.config) if row else rules.default_config()
        if generation == self.config_generation:
            self.cached = result
            self.config_at = time.monotonic()
        return self.cached or result

    async def save_config(self, value):
        result = rules.config(value)
        async with self.db() as db:
            stmt = insert(FrontendConfig).values(id=1, config=result, create_time=utc(), update_time=utc())
            await db.execute(
                stmt.on_duplicate_key_update(config=stmt.inserted.config, update_time=stmt.inserted.update_time)
            )
            await db.commit()
        self.config_generation += 1
        self.cached = result
        self.config_at = time.monotonic()
        return result

    async def ingest(self, value, request_origin, own):
        batch = rules.batch(value)
        conf = await self.get_config()
        if not rules.allowed(conf, batch["project"], request_origin, own):
            raise PermissionError("来源或项目不允许采集")
        rows = []
        for e in batch["events"]:
            rows.append(
                {
                    "occurred_at": iso(e["occurredAt"] / 1000),
                    "updated_at": e["updatedAt"],
                    "id": e["id"],
                    **{k: batch[k] for k in ("project", "app", "environment", "release")},
                    "session_id": batch["sessionId"],
                    **{k: e[k] for k in ("metric", "value", "route", "action", "device", "browser", "status")},
                    "sample_class": e["sampleClass"],
                    "sample_rate": e["sampleRate"],
                    "page_size": e["pageSize"],
                    "request_id": e["requestId"],
                    "trace_id": e["traceId"],
                    "payload": rules.encoded(e),
                }
            )
        await self.ch.insert(RAW, rows)
        await self.redis.eval(
            DIRTY, 2, K.dirty, K.revision, *sorted({str(e["occurredAt"] // 3600000 * 3600) for e in batch["events"]})
        )
        return {"accepted": len(rows)}

    def filters(self, q, p):
        terms = []
        for key in ("project", "app", "environment", "route", "action", "metric", "release", "device", "browser"):
            if q.get(key):
                p[key] = q[key]
                terms.append("`" + key + "`={" + key + ":String}")
        if "pageSize" in q:
            p["pageSize"] = q["pageSize"]
            terms.append("page_size={pageSize:UInt16}")
        return " AND ".join(terms) or "1"

    async def events(self, q):
        if q["hours"] > 720 or (q.get("sort") or "occurredAt") not in ("occurredAt", "value"):
            raise ValueError("明细时间/排序无效")
        now = time.time()
        p = {
            "start": iso(now - q["hours"] * 3600),
            "end": iso(now),
            "limit": q["limit"],
            "offset": (q["page"] - 1) * q["limit"],
        }
        where = (
            self.filters(q, p)
            + " AND occurred_at>=parseDateTime64BestEffort({start:String}) AND occurred_at<=parseDateTime64BestEffort({end:String})"
        )
        if q.get("sampleClass"):
            where += " AND sample_class={sampleClass:String}"
            p["sampleClass"] = q["sampleClass"]
        order = q["order"].upper()
        sort = "value" if q.get("sort") == "value" else "occurred_at"
        rows, total = await asyncio.gather(
            self.ch.query(
                f"SELECT payload,project,app,environment,release,session_id AS sessionId FROM {RAW} FINAL WHERE {where} ORDER BY {sort} {order},occurred_at {order},id {order},project,app,environment LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",
                p,
            ),
            self.ch.query(f"SELECT count() AS total FROM {RAW} FINAL WHERE {where}", p),
        )
        return {"rows": [{**json.loads(r.pop("payload")), **r} for r in rows], "total": int(total[0]["total"])}

    def snapshot_source(self, q, p):
        p.update(
            startHour=int((time.time() - q["hours"] * 3600) // 3600) * 3600, endHour=int(time.time() // 3600) * 3600
        )
        cols = ",".join("h.`" + x + "` AS `" + x + "`" for x in DIMS)
        return f"SELECT h.hour AS hour,{cols},h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM {HOURLY} AS h FINAL INNER JOIN (SELECT hour,revision FROM {COMMITS} FINAL WHERE hour>=toDateTime({{startHour:UInt32}},'UTC') AND hour<=toDateTime({{endHour:UInt32}},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({{startHour:UInt32}},'UTC') AND h.hour<=toDateTime({{endHour:UInt32}},'UTC') AND {self.filters(q, p)}"

    @staticmethod
    def aggregate(source, group):
        return f"SELECT {group},sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM ({source}) GROUP BY {group}"

    async def summary(self, q):
        sort = q.get("sort") or "p95"
        if sort not in ("p75", "p95", "count", "max", "poorCount", "pageSize", "errorCount", "errorRate"):
            raise ValueError("排序字段无效")
        conf = await self.get_config()
        p = {"limit": q["limit"], "offset": (q["page"] - 1) * q["limit"]}
        source = self.snapshot_source(q, p)
        group = self.aggregate(source, DIM)
        cases = []
        for metric, threshold in conf["alerts"]["thresholds"].items():
            key = "threshold" + metric
            p[key] = threshold
            cases += ["metric='" + metric + "'", "{" + key + ":Float64}"]
        threshold = "multiIf(" + ",".join(cases) + ",1e100)" if cases else "1e100"
        poor = f"arraySum(arrayMap((bucket,n) -> if(least(max,if(bucket=0,0,(pow(1.01,bucket)-1)/if(metric='CLS',1000,1)))>{threshold},n,0),histogram.1,histogram.2)) AS poorCount"
        rows, total, trend, releases, alerts, pending, errors = await asyncio.gather(
            self.ch.query(
                f"SELECT {DIM},page_size AS pageSize,count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,{PERCENTILES},{poor} FROM ({group}) ORDER BY {sort} {q['order'].upper()},{DIM} LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",
                p,
            ),
            self.ch.query(f"SELECT count() AS total FROM ({group})", p),
            self.ch.query(
                f"SELECT project,app,environment,page_size AS pageSize,formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,metric,count,errorCount,{PERCENTILES} FROM ({self.aggregate(source, 'project,app,environment,page_size,hour,metric')}) ORDER BY hour,project,app,environment,metric,page_size LIMIT 60001",
                p,
            ),
            self.ch.query(
                f"SELECT project,app,environment,page_size AS pageSize,release,metric,count,errorCount,{PERCENTILES} FROM ({self.aggregate(source, 'project,app,environment,page_size,release,metric')}) ORDER BY count DESC,project,app,environment,release,metric,page_size LIMIT 201",
                p,
            ),
            self.alerts(conf, q),
            self.redis.zcard(K.dirty),
            self.redis.hgetall(K.rollup_errors),
        )

        def normalize(row):
            if "hourLabel" in row:
                row["hour"] = row.pop("hourLabel")
            row.pop("page_size", None)
            row["count"] = int(row["count"])
            row["errorCount"] = int(row["errorCount"]) if row["metric"] == "http" else None
            row["errorRate"] = row["errorCount"] / row["count"] if row["metric"] == "http" else None
            if "pageSize" in row:
                row["pageSize"] = int(row["pageSize"])
            if "poorCount" in row:
                row["poorCount"] = int(row["poorCount"])
            return row

        return {
            "rows": list(map(normalize, rows)),
            "total": int(total[0]["total"]),
            "trend": list(map(normalize, trend[:60000])),
            "releases": list(map(normalize, releases[:200])),
            "alerts": alerts,
            "capabilities": {
                "rawRetentionDays": 30,
                "hourlyRetentionDays": 180,
                "rawMaxHours": 720,
                "histogramRelativeError": 0.01,
                "histogramResolutionMs": 0.01,
                "clsResolution": 0.00001,
                "source": "hourly_baseline",
                "aggregationIntervalSeconds": 10,
                "aggregationLagSeconds": None,
                "pendingHours": pending,
                "trendTruncated": len(trend) > 60000,
                "releaseTruncated": len(releases) > 200,
                "rollupErrors": [{"hour": iso(int(h)), "error": e} for h, e in sorted(errors.items(), reverse=True)],
                "timeRange": "utc_hour_buckets",
            },
        }

    async def rebuild_hour(self):
        pending = await self.redis.zrange(K.dirty, 0, 1023, withscores=True)
        retry = dict(await self.redis.zrange(K.retry, 0, 1023, withscores=True))
        expired = [h for h in await self.redis.hkeys(K.rollup_errors) if int(h) < time.time() - 31 * 86400]
        if expired:
            await self.redis.hdel(K.rollup_errors, *expired)
        selected = next(((h, v) for h, v in pending if retry.get(h, 0) <= time.time()), None)
        if not selected:
            return
        raw_hour, revision = selected
        hour = int(raw_hour)
        revision = int(revision)
        if hour < time.time() - 30 * 86400:
            await self.redis.hset(K.rollup_errors, raw_hour, "明细超出30天,无法重建")
            await self.redis.expire(K.rollup_errors, 31 * 86400)
            await self.redis.zrem(K.dirty, raw_hour)
            await self.redis.zrem(K.retry, raw_hour)
            return
        try:
            rows = await self.ch.query(
                f"SELECT {DIM},{BUCKET} AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM {RAW} FINAL WHERE occurred_at>=toDateTime({{hour:UInt32}},'UTC') AND occurred_at<toDateTime({{end:UInt32}},'UTC') AND sample_class='baseline' GROUP BY {DIM},bucket LIMIT 100001",
                {"hour": hour, "end": hour + 3600},
            )
            if len(rows) > 100000:
                raise ValueError("单小时直方图分桶超过100000")
            groups = {}
            for r in rows:
                key = tuple(r[d] for d in DIMS)
                g = groups.setdefault(
                    key,
                    {
                        **{d: r[d] for d in DIMS},
                        "hour": iso(hour),
                        "revision": revision,
                        "count": 0,
                        "error_count": 0,
                        "maximum": 0,
                        "buckets": [],
                        "counts": [],
                    },
                )
                if len(groups) > 10000:
                    raise ValueError("单小时维度超过10000")
                g["count"] += int(r["n"])
                g["error_count"] += int(r["failures"])
                g["maximum"] = max(g["maximum"], r["maximum"])
                g["buckets"].append(int(r["bucket"]))
                g["counts"].append(int(r["n"]))
            snapshots = list(groups.values())
            if len(rules.encoded(snapshots).encode()) > 16 * 1024 * 1024:
                raise ValueError("小时快照超过16MiB")
            await self.ch.insert(HOURLY, snapshots)
            await self.ch.insert(COMMITS, [{"hour": iso(hour), "revision": revision}])
            await self.redis.eval(CLEAN, 1, K.dirty, raw_hour, str(revision))
            await self.redis.zrem(K.retry, raw_hour)
            await self.redis.hdel(K.rollup_errors, raw_hour)
        except Exception as error:
            await self.redis.zadd(K.retry, {raw_hour: int(time.time()) + 60})
            await self.redis.hset(K.rollup_errors, raw_hour, str(error)[:256])
            await self.redis.expire(K.rollup_errors, 31 * 86400)
            raise

    async def alerts(self, conf, q=None):
        if not conf["enabled"] or not conf["alerts"]["enabled"]:
            return []
        a = conf["alerts"]
        window = a["windowMinutes"] * 60
        end = int(time.time() // window) * window
        p = {"start": end - a["consecutiveWindows"] * window, "end": end, "window": window}
        where = self.filters(q, p) if q else "environment='production'"
        rows = await self.ch.query(
            f"SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{{window:UInt32}})*{{window:UInt32}} AS window,{BUCKET} AS bucket,count() AS n,max(value) AS maximum FROM {RAW} FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({{start:UInt32}},'UTC') AND occurred_at<toDateTime({{end:UInt32}},'UTC') AND {where} GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001",
            p,
        )
        if len(rows) > 100000:
            raise ValueError("告警维度超过100000")
        groups = {}
        identity = ("project", "app", "environment", "route", "action", "metric", "pageSize")
        for r in rows:
            if r["metric"] not in a["thresholds"] or not any(
                p["enabled"] and p["id"] == r["project"] for p in conf["projects"]
            ):
                continue
            key = tuple(r[k] for k in identity)
            windows = groups.setdefault(key, {})
            b = windows.setdefault(int(r["window"]), {"hist": [], "max": 0, "count": 0})
            b["hist"].append((int(r["bucket"]), int(r["n"])))
            b["max"] = max(b["max"], r["maximum"])
            b["count"] += int(r["n"])
        result = []
        for key, windows in groups.items():
            if len(windows) != a["consecutiveWindows"] or any(w["count"] < a["minSamples"] for w in windows.values()):
                continue
            row = dict(zip(identity, key))
            threshold = a["thresholds"][row["metric"]]
            values = [hist_quantile(w["hist"], w["max"], row["metric"]) for w in windows.values()]
            state = (
                "breach"
                if all(v > threshold for v in values)
                else "healthy"
                if all(v <= threshold for v in values)
                else None
            )
            if state:
                result.append(
                    {
                        **row,
                        "pageSize": int(row["pageSize"]),
                        "threshold": threshold,
                        "count": sum(w["count"] for w in windows.values()),
                        "p75": max(values),
                        "state": state,
                        "windowEnd": iso(end),
                        "windows": a["consecutiveWindows"],
                    }
                )
        return sorted(result, key=lambda r: "\0".join(str(r[k]) for k in identity))

    async def publish_alerts(self, token):
        conf = await self.get_config()
        a = conf["alerts"]
        if not conf["enabled"] or not a["enabled"]:
            return
        signature = alert_signature(conf)
        state_round = (
            hashlib.sha256(signature.encode()).hexdigest() + ":" + str(int(time.time() // (a["windowMinutes"] * 60)))
        )
        round_id = state_round + ":" + str(await self.redis.get(K.revision) or "0")
        if await self.redis.get(K.alert_round) == round_id:
            return
        states = await self.redis.hgetall(K.alert_states)
        expired = [k for k, v in states.items() if int(v.rsplit(":", 1)[-1]) < time.time() - 31 * 86400]
        if expired:
            await self.redis.hdel(K.alert_states, *expired)
            for key in expired:
                states.pop(key)
        if len(states) >= 10000:
            expired = sorted(states, key=lambda k: int(states[k].rsplit(":", 1)[-1]))[: len(states) - 9000]
            await self.redis.hdel(K.alert_states, *expired)
            for key in expired:
                states.pop(key)
        for row in await self.alerts(conf):
            if not await self.redis.eval(
                "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0",
                1,
                K.lease,
                token,
            ):
                return
            ident = "\0".join(
                str(row[k]) for k in ("project", "app", "environment", "route", "action", "metric", "pageSize")
            )
            key = hashlib.sha256(ident.encode()).hexdigest()[:32]
            prefix = state_round + ":" + row["state"] + ":"
            if states.get(key, "").startswith(prefix):
                continue
            async with self.db() as db:
                previous = await db.get(FrontendAlert, key)
                if row["state"] == "breach" or previous:
                    stmt = insert(FrontendAlert).values(id=key, state=row["state"], payload=row, updated_at=utc())
                    await db.execute(
                        stmt.on_duplicate_key_update(
                            state=stmt.inserted.state,
                            payload=stmt.inserted.payload,
                            updated_at=stmt.inserted.updated_at,
                        )
                    )
                    await db.commit()
            if len(states) >= 10000:
                old = next(iter(states))
                await self.redis.hdel(K.alert_states, old)
                states.pop(old)
            state = prefix + str(int(time.time()))
            await self.redis.hset(K.alert_states, key, state)
            await self.redis.expire(K.alert_states, 31 * 86400)
            states[key] = state
        await self.redis.eval(
            "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('SET',KEYS[2],ARGV[2],'EX',86400) end return 0",
            2,
            K.lease,
            K.alert_round,
            token,
            round_id,
        )
        async with self.db() as db:
            ids = (
                await db.scalars(
                    select(FrontendAlert.id)
                    .where(FrontendAlert.state == "healthy", FrontendAlert.updated_at < utc() - timedelta(days=30))
                    .order_by(FrontendAlert.updated_at, FrontendAlert.id)
                    .limit(1000)
                )
            ).all()
            if ids:
                await db.execute(
                    delete(FrontendAlert).where(
                        FrontendAlert.id.in_(ids),
                        FrontendAlert.state == "healthy",
                        FrontendAlert.updated_at < utc() - timedelta(days=30),
                    )
                )
                await db.commit()

    async def alert_history(self, q):
        conditions = []
        for field in ("project", "app", "environment"):
            if q.get(field):
                conditions.append(FrontendAlert.payload[field].as_string() == q[field])
        if q.get("state"):
            conditions.append(FrontendAlert.state == q["state"])
        async with self.db() as db:
            total = await db.scalar(select(func.count()).select_from(FrontendAlert).where(*conditions))
            rows = (
                await db.scalars(
                    select(FrontendAlert)
                    .where(*conditions)
                    .order_by(FrontendAlert.updated_at.desc(), FrontendAlert.id)
                    .offset((q["page"] - 1) * q["limit"])
                    .limit(q["limit"])
                )
            ).all()
            return {
                "rows": [
                    {
                        **r.payload,
                        "id": r.id,
                        "updatedAt": r.updated_at.replace(tzinfo=UTC)
                        .isoformat(timespec="milliseconds")
                        .replace("+00:00", "Z"),
                    }
                    for r in rows
                ],
                "total": total,
            }

    async def cleanup(self):
        hour = str(int(time.time() // 3600))
        if await self.redis.get(K.cleanup_round) == hour:
            return
        await self.redis.set(K.cleanup_round, hour, ex=172800)
        rows = await self.ch.query(
            f"SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM {HOURLY} AS h INNER JOIN (SELECT hour,revision FROM {COMMITS} FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24"
        )
        # Values originate in CH numeric columns, cast before formatting fixed maintenance SQL.
        if rows:
            await self.ch.command(
                "DELETE FROM "
                + HOURLY
                + " WHERE "
                + " OR ".join(
                    f"(hour=toDateTime({int(r['bucketHour'])},'UTC') AND revision<{int(r['committedRevision'])})"
                    for r in rows
                )
                + " SETTINGS lightweight_deletes_sync=0"
            )

    async def maintain(self):
        token = str(uuid.uuid4())
        if not await self.redis.set(K.lease, token, ex=60, nx=True):
            return
        try:
            try:
                await self.rebuild_hour()
            except Exception:
                log.exception("hour rebuild failed; retained dirty hour with backoff")
            if await self.redis.get(K.lease) == token:
                await self.publish_alerts(token)
            if await self.redis.get(K.lease) == token:
                await self.cleanup()
        finally:
            await self.redis.eval(RELEASE, 1, K.lease, token)

    async def start(self):
        if settings.disable_cron:
            return

        async def loop():
            while True:
                await asyncio.sleep(10)
                try:
                    await self.maintain()
                except Exception:
                    log.exception("frontend performance maintenance failed")

        self.task = asyncio.create_task(loop())

    async def stop(self):
        if self.task:
            self.task.cancel()
            try:
                await self.task
            except asyncio.CancelledError:
                pass


service = FrontendService()
