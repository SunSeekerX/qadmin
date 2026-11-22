"""Browser telemetry wire contract shared with qadmin Go/Nest/Rust."""

import json
import math
import re
import time
from urllib.parse import urlsplit

METRICS = (
    "LCP",
    "INP",
    "CLS",
    "FCP",
    "TTFB",
    "route_ready",
    "action",
    "http",
    "longtask",
    "loaf",
    "dom_nodes",
    "vue_components",
)


def default_config():
    return {
        "enabled": True,
        "projects": [{"id": "qadmin", "name": "qadmin", "enabled": True, "origins": []}],
        "alerts": {
            "enabled": True,
            "minSamples": 20,
            "windowMinutes": 15,
            "consecutiveWindows": 2,
            "thresholds": {"INP": 200, "LCP": 2500, "CLS": 0.1, "route_ready": 2000, "action": 1000, "http": 2000},
        },
    }


def encoded(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"), allow_nan=False)


def obj(value):
    if not isinstance(value, dict):
        raise TypeError("必须是对象")
    return value


def text(value, maximum, empty=False, identifier=False):
    if (
        not isinstance(value, str)
        or (not empty and not value)
        or len(value.encode()) > maximum
        or re.search(r"[\x00-\x1f\x7f]", value)
    ):
        raise ValueError("文本字段无效")
    if identifier and value and not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.:-]*", value):
        raise ValueError("标识无效")
    return value


def num(value, low, high, integer=False):
    if (
        type(value) not in (int, float)
        or not math.isfinite(value)
        or not low <= value <= high
        or integer
        and int(value) != value
    ):
        raise ValueError("数值无效")
    return int(value) if integer else value


def boolean(value):
    if type(value) is not bool:
        raise TypeError("开关必须是布尔值")
    return value


def origin(value):
    u = urlsplit(text(value, 256))
    if (
        u.scheme not in ("http", "https")
        or not u.hostname
        or u.username
        or u.password
        or u.path not in ("", "/")
        or u.query
        or u.fragment
    ):
        raise ValueError("来源必须是HTTP(S) Origin")
    host = u.hostname.lower()
    if ":" in host:
        host = "[" + host + "]"
    port = u.port
    return u.scheme + "://" + host + (":" + str(port) if port and port != {"http": 80, "https": 443}[u.scheme] else "")


def config(value):
    value = obj(value)
    a = obj(value.get("alerts"))
    projects = value.get("projects")
    if not isinstance(projects, list) or not 1 <= len(projects) <= 32:
        raise ValueError("项目数量须为1-32")
    result = []
    seen = set()
    for p in projects:
        p = obj(p)
        ident = text(p.get("id"), 64, identifier=True)
        if ident in seen:
            raise ValueError("项目重复")
        seen.add(ident)
        origins = p.get("origins")
        if not isinstance(origins, list) or len(origins) > 20:
            raise ValueError("来源最多20个")
        result.append(
            {
                "id": ident,
                "name": text(p.get("name"), 128),
                "enabled": boolean(p.get("enabled")),
                "origins": list(dict.fromkeys(origin(o) for o in origins)),
            }
        )
    thresholds = {}
    for key, val in obj(a.get("thresholds")).items():
        if key not in METRICS:
            raise ValueError("指标无效")
        thresholds[key] = num(val, 0.000001, 86400000)
    return {
        "enabled": boolean(value.get("enabled")),
        "projects": result,
        "alerts": {
            "enabled": boolean(a.get("enabled")),
            "minSamples": num(a.get("minSamples"), 2, 100000, True),
            "windowMinutes": num(a.get("windowMinutes"), 5, 60, True),
            "consecutiveWindows": num(a.get("consecutiveWindows"), 2, 4, True),
            "thresholds": thresholds,
        },
    }


def metadata(value, numeric=False):
    if value is None:
        return {}
    value = obj(value)
    if len(value) > (12 if numeric else 16) or len(encoded(value).encode()) > 4096:
        raise ValueError("附加信息过长")
    out = {}
    for key, val in value.items():
        text(key, 64, identifier=True)
        out[key] = (
            num(val, 0, 86400000)
            if numeric
            else val
            if type(val) is bool
            else num(val, -86400000, 86400000)
            if type(val) in (int, float)
            else text(val, 256, True)
        )
    return out


def optional(value, key, default):
    field = value.get(key)
    return default if field is None else field


def batch(value, now=None):
    value = obj(value)
    now = now or int(time.time() * 1000)
    if len(encoded(value).encode()) > 65536:
        raise ValueError("上报超过64KiB")
    events = value.get("events")
    if not isinstance(events, list) or not 1 <= len(events) <= 50:
        raise ValueError("事件须为1-50条")
    out = {
        k: text(value.get(k), n, identifier=True)
        for k, n in [("project", 64), ("app", 32), ("environment", 32), ("sessionId", 128)]
    }
    out["release"] = text(value.get("release"), 128, True)
    out["events"] = []
    seen = set()
    for e in events:
        e = obj(e)
        ident = text(e.get("id"), 128, identifier=True)
        if ident in seen:
            raise ValueError("同批ID重复")
        seen.add(ident)
        at = num(e.get("occurredAt"), now - 29 * 86400000, now + 60000, True)
        metric = e.get("metric")
        kind = e.get("sampleClass")
        device = e.get("device")
        if (
            metric not in METRICS
            or kind not in ("baseline", "diagnostic")
            or device not in ("desktop", "mobile", "tablet", "unknown")
        ):
            raise ValueError("指标/采样/设备无效")
        route = text(e.get("route"), 256)
        if not route.startswith("/") or "?" in route or "#" in route:
            raise ValueError("页面必须为路径模板")
        caps = optional(e, "capabilities", [])
        if not isinstance(caps, list) or len(caps) > 20:
            raise ValueError("能力无效")
        row = {
            "id": ident,
            "occurredAt": at,
            "updatedAt": num(e.get("updatedAt"), at, now + 60000, True),
            "metric": metric,
            "value": num(e.get("value"), 0, 86400000),
            "sampleClass": kind,
            "sampleRate": num(e.get("sampleRate"), 5e-324, 1),
            "device": device,
            "route": route,
            "pageSize": num(optional(e, "pageSize", 0), 0, 1000, True),
            "status": num(optional(e, "status", 0), 0, 65535, True),
            "durationParts": metadata(e.get("durationParts"), True),
            "attribution": metadata(e.get("attribution")),
            "capabilities": [text(c, 64) for c in caps],
        }
        row["browser"] = text(e.get("browser"), 32, identifier=True)
        for key in ("action", "requestId", "traceId"):
            row[key] = text(optional(e, key, ""), 128, True, True)
        out["events"].append(row)
    return out


def allowed(conf, project, request_origin, own):
    p = next((p for p in conf["projects"] if p["id"] == project), None)
    if not conf["enabled"] or not p or not p["enabled"]:
        return False
    try:
        return origin(request_origin) in (p["origins"] or [origin(own)])
    except (ValueError, TypeError):
        return False


def query(value):
    out = {"project": "qadmin", "environment": "production", "hours": 24, "page": 1, "limit": 50, "order": "desc"}
    for k in (
        "project",
        "app",
        "environment",
        "route",
        "action",
        "metric",
        "release",
        "device",
        "browser",
        "state",
        "sampleClass",
        "sort",
        "order",
    ):
        if k in value:
            out[k] = text(value[k], 256 if k == "route" else 128, True)
    for k, size, empty in [
        ("project", 64, False),
        ("environment", 32, False),
        ("app", 32, True),
        ("action", 128, True),
        ("browser", 32, True),
    ]:
        if k in out:
            text(out[k], size, empty, True)
    for k, lo, hi in [("hours", 1, 4320), ("page", 1, 10000), ("limit", 1, 1000), ("pageSize", 0, 1000)]:
        if k in value:
            if not re.fullmatch(r"\d+", str(value[k])):
                raise ValueError("分页/时间参数无效")
            out[k] = num(int(value[k]), lo, hi, True)
    for k, opts in [
        ("order", ("asc", "desc")),
        ("sampleClass", ("", "baseline", "diagnostic")),
        ("state", ("", "breach", "healthy")),
        ("metric", ("",) + METRICS),
        ("device", ("", "desktop", "mobile", "tablet", "unknown")),
    ]:
        if k in out and out[k] not in opts:
            raise ValueError("筛选参数无效")
    if out.get("sort") and out["sort"] not in (
        "occurredAt",
        "value",
        "p75",
        "p95",
        "count",
        "max",
        "poorCount",
        "pageSize",
        "errorCount",
        "errorRate",
    ):
        raise ValueError("排序参数无效")
    return out
