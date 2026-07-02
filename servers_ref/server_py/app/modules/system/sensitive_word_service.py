# 敏感词服务（对齐 NestJS SensitiveWordService）；sensitive_word 为全局表无租户隔离
# DFA trie 为 L1 进程内缓存：启用词低频变更，本实例写后即重建；多实例靠各自写或重启自愈
# FastAPI 多 worker 进程各持一份 trie，与 NestJS 进程内单例语义一致（注释见 NestJS 原文）
from sqlalchemy import delete, func, select

from app.core.response import ApiException
from app.libs import utc_now
from app.modules.system.sensitive_word_entities import SensitiveWord


# ========== 纯函数：DFA trie 构建与匹配（对齐 NestJS buildTrie/matchAll/replaceAll）==========


# trie 节点用嵌套 dict：{"children": {char: node}, "end": bool}
def _build_trie(words: list[str]) -> dict:
    root: dict = {"children": {}, "end": False}
    for word in words:
        if not word:
            continue
        node = root
        for char in word:
            if char not in node["children"]:
                node["children"][char] = {"children": {}, "end": False}
            node = node["children"][char]
        node["end"] = True
    return root


# 返回文本命中的敏感词（去重，保持 NestJS Set 顺序由 dict 保序模拟）
def _match_all(root: dict, text: str) -> list[str]:
    found: dict[str, None] = {}
    length = len(text)
    for i in range(length):
        node = root
        j = i
        while j < length and text[j] in node["children"]:
            node = node["children"][text[j]]
            j += 1
            if node["end"]:
                found[text[i:j]] = None
    return list(found.keys())


# 将命中的敏感词替换为掩码字符（对齐 NestJS replaceAll：贪婪取最长命中区间）
def _replace_all(root: dict, text: str, mask_char: str) -> str:
    chars = list(text)
    length = len(text)
    for i in range(length):
        node = root
        j = i
        last_end = -1
        while j < length and text[j] in node["children"]:
            node = node["children"][text[j]]
            j += 1
            if node["end"]:
                last_end = j
        for k in range(i, last_end):
            chars[k] = mask_char
    return "".join(chars)


# ========== L1 进程内 trie 状态 ==========

# 模块级单例 trie 与加载标志；首次 validate/replace 时惰性 reload，写操作后主动 reload
_trie: dict = _build_trie([])
_loaded: bool = False


# 从 DB 重建内存 DFA（仅取启用 status='0' 的词，对齐 NestJS reload）
async def reload(db) -> None:
    global _trie, _loaded
    rows = (await db.execute(select(SensitiveWord.word).where(SensitiveWord.status == "0"))).scalars().all()
    _trie = _build_trie(list(rows))
    _loaded = True


# 确保 trie 已加载（对齐 NestJS onModuleInit；Python 无启动钩子，首次访问惰性加载）
async def _ensure_loaded(db) -> None:
    if not _loaded:
        await reload(db)


# 返回文本命中的敏感词列表（对齐 NestJS validate）
async def validate(db, text: str) -> list[str]:
    if not text:
        return []
    await _ensure_loaded(db)
    return _match_all(_trie, text)


# 文本是否合规（无敏感词，对齐 NestJS isValid）
async def is_valid(db, text: str) -> bool:
    return len(await validate(db, text)) == 0


# 将敏感词替换为掩码（对齐 NestJS replace）
async def replace(db, text: str, mask_char: str = "*") -> str:
    if not text:
        return text
    await _ensure_loaded(db)
    return _replace_all(_trie, text, mask_char)


# ========== CRUD ==========


# 行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _to_dict(row: SensitiveWord) -> dict:
    return {
        "id": row.id,
        "word": row.word,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 分页查询（word 模糊，status 精确，createTime 升序，对齐 NestJS list）
async def list_sensitive_word(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(SensitiveWord)
    if query.get("word"):
        stmt = stmt.where(SensitiveWord.word.like(f"%{query['word']}%"))
    if query.get("status"):
        stmt = stmt.where(SensitiveWord.status == query["status"])

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    stmt = stmt.order_by(SensitiveWord.create_time.asc())
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_to_dict(row) for row in rows], total


# 按 id 查询单条（对齐 NestJS findById）
async def find_by_id(db, word_id: int) -> dict | None:
    row = (await db.execute(select(SensitiveWord).where(SensitiveWord.id == word_id))).scalar_one_or_none()
    return _to_dict(row) if row else None


# 新增（时间显式控制，写后重建 trie，对齐 NestJS add）
async def add(db, dto: dict, oper: str) -> None:
    now = utc_now()
    row = SensitiveWord(
        word=dto["word"],
        status=dto.get("status") or "0",
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    await reload(db)


# 修改（update_time 显式控制，写后重建 trie，对齐 NestJS update：仅改 word/status）
async def update(db, dto: dict, oper: str) -> None:
    word_id = dto["id"]
    row = (await db.execute(select(SensitiveWord).where(SensitiveWord.id == word_id))).scalar_one_or_none()
    if not row:
        raise ApiException("敏感词不存在")
    row.word = dto["word"]
    row.status = dto.get("status") or "0"
    row.update_by = oper
    row.update_time = utc_now()
    await db.flush()
    await reload(db)


# 按 id 数组删除（全局表无租户过滤，写后重建 trie，对齐 NestJS delete）
async def remove(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(SensitiveWord).where(SensitiveWord.id.in_(ids)))
    await db.flush()
    await reload(db)
