using System.Security.Cryptography;
using System.Text;

namespace QAdmin.Common;

public static class CryptoUtil
{
    // 通用 MD5 散列（非密码用途：重复提交指纹等）
    public static string Md5Hex(string input)
    {
        var bytes = MD5.HashData(Encoding.UTF8.GetBytes(input));
        return Convert.ToHexStringLower(bytes);
    }

    // 密码：纯 bcrypt，salt 字段写空串（init.sql 种子已是 bcrypt hash）
    public static (string hash, string salt) HashPassword(string plain) =>
        (BCrypt.Net.BCrypt.HashPassword(plain), "");

    public static bool VerifyPassword(string plain, string? salt, string? hashed)
    {
        if (string.IsNullOrEmpty(hashed)) return false;
        try { return BCrypt.Net.BCrypt.Verify(plain, hashed); }
        catch { return false; }
    }

    // nanoid：默认字母表 A-Za-z0-9_-（64 字符），对齐 NestJS nanoid 默认
    private const string NanoAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";

    public static string NanoId(int size = 21)
    {
        var bytes = RandomNumberGenerator.GetBytes(size);
        var sb = new StringBuilder(size);
        foreach (var b in bytes) sb.Append(NanoAlphabet[b & 63]);
        return sb.ToString();
    }
}
