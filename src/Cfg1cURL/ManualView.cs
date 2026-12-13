using System.Text;
using System.Text.RegularExpressions;

namespace Cfg1cURL;

internal sealed class ManualView : UserControl
{
    private readonly ComboBox chapters = new() { Dock = DockStyle.Fill, DropDownStyle = ComboBoxStyle.DropDownList };
    private readonly TextBox search = new() { Dock = DockStyle.Fill, PlaceholderText = "Поиск по справке (Ctrl+F)" };
    private readonly RichTextBox body = new()
    {
        Dock = DockStyle.Fill, ReadOnly = true, BackColor = SystemColors.Window, HideSelection = false,
        DetectUrls = false, ScrollBars = RichTextBoxScrollBars.Vertical, BorderStyle = BorderStyle.FixedSingle
    };

    internal ManualView()
    {
        Dock = DockStyle.Fill;
        var next = new Button { Text = "Найти далее", AutoSize = true };
        var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 3, RowCount = 2 };
        layout.ColumnStyles.Add(new(SizeType.Percent, 48));
        layout.ColumnStyles.Add(new(SizeType.Percent, 52));
        layout.ColumnStyles.Add(new(SizeType.AutoSize));
        layout.RowStyles.Add(new(SizeType.AutoSize));
        layout.RowStyles.Add(new(SizeType.Percent, 100));
        layout.Controls.Add(chapters, 0, 0);
        layout.Controls.Add(search, 1, 0);
        layout.Controls.Add(next, 2, 0);
        layout.Controls.Add(body, 0, 1);
        layout.SetColumnSpan(body, 3);
        Controls.Add(layout);
        Load += (_, _) => Render();
        next.Click += (_, _) => FindNext();
        search.TextChanged += (_, _) => search.BackColor = SystemColors.Window;
        search.KeyDown += (_, e) =>
        {
            if (e.KeyCode != Keys.Enter) return;
            e.SuppressKeyPress = true;
            FindNext();
        };
    }

    internal void FocusSearch()
    {
        search.Focus();
        search.SelectAll();
    }

    private void FindNext()
    {
        string query = search.Text.Trim();
        if (query.Length == 0) { FocusSearch(); return; }
        string text = body.Text;
        int offset = body.SelectionStart + body.SelectionLength;
        int index = text.IndexOf(query, offset, StringComparison.OrdinalIgnoreCase);
        if (index < 0) index = text.IndexOf(query, StringComparison.OrdinalIgnoreCase);
        search.BackColor = index < 0 ? Color.MistyRose : SystemColors.Window;
        if (index < 0) return;
        body.Select(index, query.Length);
        body.ScrollToCaret();
    }

    internal static string FormatManual(string manual, Action<string, int> heading)
    {
        bool code = false;
        var text = new StringBuilder();
        foreach (var raw in manual.Split('\n'))
        {
            var line = raw.TrimEnd();
            if (line.StartsWith("~~~")) { code = !code; continue; }
            if (code) { text.Append(raw.TrimEnd('\r')).Append('\n'); continue; }
            if (line.StartsWith("|---")) continue;
            line = Regex.Replace(line, @"\[([^\]]+)\]\(([^)]+)\)", "$1 ($2)").Replace("**", "").Replace("`", "");
            if (line.StartsWith('#'))
            {
                line = line.TrimStart('#', ' ');
                heading(line, text.Length);
            }
            if (line.StartsWith('|'))
                line = string.Join("  —  ", line.Trim('|').Split('|', StringSplitOptions.TrimEntries));
            text.Append(line).Append('\n');
        }
        return text.ToString();
    }

    private void Render()
    {
        if (chapters.Items.Count > 0) return;
        var sections = new List<(int Start, int Length)>();
        body.Text = FormatManual(Documentation.Manual, (line, start) =>
        {
            chapters.Items.Add(line);
            sections.Add((start, line.Length));
        });
        using var heading = new Font(body.Font.FontFamily, body.Font.Size + 2, FontStyle.Bold);
        foreach (var (start, length) in sections)
        {
            body.Select(start, length);
            body.SelectionFont = heading;
            body.SelectionColor = SystemColors.HotTrack;
        }
        chapters.SelectedIndexChanged += (_, _) =>
        {
            if (chapters.SelectedIndex < 0) return;
            body.Select(sections[chapters.SelectedIndex].Start, 0);
            body.ScrollToCaret();
        };
        chapters.SelectedIndex = 0;
    }
}
