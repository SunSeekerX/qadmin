using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// ========== 纯函数：DFA trie 构建与匹配（逐字对齐 NestJS sensitive_word.service.ts）==========

internal sealed class TrieNode
{
    public Dictionary<char, TrieNode> Children { get; } = new();
    public bool End { get; set; }
}

internal static class SensitiveDfa
{
    public static TrieNode BuildTrie(IEnumerable<string> words)
    {
        var root = new TrieNode();
        foreach (var word in words)
        {
            if (string.IsNullOrEmpty(word)) continue;
            var node = root;
            foreach (var ch in word)
            {
                if (!node.Children.TryGetValue(ch, out var next))
                {
                    next = new TrieNode();
                    node.Children[ch] = next;
                }
                node = next;
            }
            node.End = true;
        }
        return root;
    }

    // 返回文本命中的敏感词（去重）
    public static List<string> MatchAll(TrieNode root, string text)
    {
        var found = new HashSet<string>();
        for (var i = 0; i < text.Length; i++)
        {
            var node = root;
            var j = i;
            while (j < text.Length && node.Children.TryGetValue(text[j], out var next))
            {
                node = next;
                j++;
                if (node.End) found.Add(text.Substring(i, j - i));
            }
        }
        return found.ToList();
    }

    // 将命中的敏感词替换为掩码字符
    public static string ReplaceAll(TrieNode root, string text, char maskChar)
    {
        var chars = text.ToCharArray();
        for (var i = 0; i < text.Length; i++)
        {
            var node = root;
            var j = i;
            var lastEnd = -1;
            while (j < text.Length && node.Children.TryGetValue(text[j], out var next))
            {
                node = next;
                j++;
                if (node.End) lastEnd = j;
            }
            for (var k = i; k < lastEnd; k++) chars[k] = maskChar;
        }
        return new string(chars);
    }
}

// ========== Service ==========

// 敏感词服务（对齐 NestJS SensitiveWordService）。
// L1 进程内 DFA：Service 在 C# 注册为 scoped（每请求新建），故 trie 提升为 static 字段做进程级共享，
// 对齐 NestJS Service 单例内的进程内 trie；启用词低频变更，本进程写后即重建，多实例靠各自写或重启自愈。
// NestJS 用 onModuleInit 启动即 reload；此处改为首次访问 lazy 构建（避免改 Program 接线），行为等价。
public sealed class SensitiveWordService
{
    // volatile 引用：无锁读，写时整体替换引用（对齐 NestJS 单线程写后整体 this.trie 替换语义）
    private static volatile TrieNode? _trie;
    private static readonly SemaphoreSlim _loadLock = new(1, 1);

    private readonly ISqlSugarClient _db;

    public SensitiveWordService(ISqlSugarClient db) => _db = db;

    // 从 DB 重建进程内 DFA（仅纳入 status='0' 的启用词，对齐 NestJS reload）
    public async Task ReloadAsync()
    {
        var words = await _db.Queryable<SensitiveWord>()
            .Where(w => w.Status == "0").Select(w => w.Word).ToListAsync();
        _trie = SensitiveDfa.BuildTrie(words);
    }

    // 保证 trie 已构建（lazy，首次访问触发；双检 + 锁防并发重复构建）
    private async Task<TrieNode> EnsureTrieAsync()
    {
        var trie = _trie;
        if (trie != null) return trie;
        await _loadLock.WaitAsync();
        try
        {
            if (_trie == null) await ReloadAsync();
            return _trie!;
        }
        finally
        {
            _loadLock.Release();
        }
    }

    // 返回文本命中的敏感词列表（对齐 NestJS validate）
    public async Task<List<string>> ValidateAsync(string? text)
    {
        if (string.IsNullOrEmpty(text)) return new List<string>();
        var trie = await EnsureTrieAsync();
        return SensitiveDfa.MatchAll(trie, text);
    }

    // 文本是否合规（无敏感词，对齐 NestJS isValid）
    public async Task<bool> IsValidAsync(string? text) => (await ValidateAsync(text)).Count == 0;

    // 将敏感词替换为掩码（对齐 NestJS replace，默认 '*'）
    public async Task<string?> ReplaceAsync(string? text, char maskChar = '*')
    {
        if (string.IsNullOrEmpty(text)) return text;
        var trie = await EnsureTrieAsync();
        return SensitiveDfa.ReplaceAll(trie, text, maskChar);
    }

    // 分页查询：word 模糊、status 精确，create_time 升序（对齐 NestJS findAndCount order createTime:1）
    public async Task<PageResult<SensitiveWord>> ListAsync(ReqSensitiveWordList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SensitiveWord>()
            .WhereIF(!string.IsNullOrEmpty(req.Word), w => w.Word.Contains(req.Word!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), w => w.Status == req.Status)
            .OrderBy(w => w.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SensitiveWord>(rows, total);
    }

    public async Task<SensitiveWord?> FindByIdAsync(int id) =>
        await _db.Queryable<SensitiveWord>().InSingleAsync(id);

    // 新增（对齐 NestJS add：无唯一校验，仅设 word/status + create_time/update_time，不写 by 字段，写后 reload）
    public async Task AddAsync(ReqAddSensitiveWord req)
    {
        var now = TimeUtil.NowUtc;
        var entity = new SensitiveWord
        {
            Word = req.Word, Status = req.Status, CreateTime = now, UpdateTime = now,
        };
        await _db.Insertable(entity).ExecuteCommandAsync();
        await ReloadAsync();
    }

    // 编辑（对齐 NestJS update：仅校验存在性，更新 word/status/update_time，不写 update_by，写后 reload）
    public async Task UpdateAsync(ReqUpdateSensitiveWord req)
    {
        _ = await FindByIdAsync(req.Id) ?? throw new ApiException("敏感词不存在");
        await _db.Updateable<SensitiveWord>()
            .SetColumns(w => new SensitiveWord
            {
                Word = req.Word, Status = req.Status, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(w => w.Id == req.Id).ExecuteCommandAsync();
        await ReloadAsync();
    }

    // 按 id 批量硬删（对齐 NestJS delete：IN 一条 SQL，写后 reload）
    public async Task DeleteAsync(List<int> ids)
    {
        await _db.Deleteable<SensitiveWord>().Where(w => ids.Contains(w.Id)).ExecuteCommandAsync();
        await ReloadAsync();
    }
}
