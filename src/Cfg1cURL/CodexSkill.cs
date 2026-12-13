using System.Security.Cryptography;
using System.Text;

namespace Cfg1cURL;

internal static class CodexSkill
{
    private const string Marker = "<!-- Cfg1cURL SHA256 ";
    private static readonly UTF8Encoding Utf8 = new(false, true);

    // Check both the installing copy and the payload before updating or removing an older skill.
    internal static byte[] Render(string template, string exe)
    {
        if (exe.Any(char.IsControl))
            throw new ArgumentException("Недопустимый путь к программе.");
        // PowerShell also treats typographic apostrophes as delimiters of single-quoted strings.
        string literal = System.Text.RegularExpressions.Regex.Replace(exe, "['\u2018-\u201B]", "$0$0");
        string body = template.Replace("@@CFG1CURL_EXE@@", literal).TrimEnd() + "\n\n";
        return Utf8.GetBytes(body + Signature(body, exe));
    }

    private static string Signature(string body, string exe) =>
        Marker + Convert.ToHexString(SHA256.HashData(Utf8.GetBytes(exe.ToUpperInvariant() + "\0" + body))) + " -->\n";

    private static bool Owned(byte[] data, string exe)
    {
        string text;
        try { text = Utf8.GetString(data); }
        catch (DecoderFallbackException) { return false; }
        int end = text.LastIndexOf(Marker, StringComparison.Ordinal);
        return end >= 0 && text[end..] == Signature(text[..end], exe);
    }

    internal static void Change(string home, string exe, bool enable, Action commitConfig)
    {
        string skills = Path.Combine(home, "skills");
        string folder = Path.Combine(skills, "cfg1curl");
        string path = Path.Combine(folder, "SKILL.md");
        if (new DirectoryInfo(skills).LinkTarget != null || new DirectoryInfo(folder).LinkTarget != null ||
            new FileInfo(path).LinkTarget != null)
        {
            if (enable) throw new IOException("Навык или его каталог является ссылкой. Проверьте папку skills.");
            commitConfig();
            return;
        }
        byte[]? original = LocalFile.Read(path);
        if (original != null && !Owned(original, exe))
        {
            if (enable) throw new InvalidOperationException("Навык cfg1curl изменён или принадлежит другой копии. Файлы сохранены.");
            commitConfig();
            return;
        }
        if (enable && original == null && Directory.Exists(folder) && Directory.EnumerateFileSystemEntries(folder).Any())
            throw new IOException("Папка навыка cfg1curl уже занята.");
        byte[]? updated = enable ? Render(Documentation.Skill, exe) : null;
        LocalFile.Write(path, original, updated);
        try { commitConfig(); }
        catch
        {
            LocalFile.Write(path, updated, original);
            throw;
        }
        if (!enable && original != null)
        {
            // Only remove an empty directory. Preserve files added by the user.
            try { Directory.Delete(folder); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
    }
}
