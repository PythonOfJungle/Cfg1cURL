namespace Cfg1cURL;

internal sealed class MainForm : Form
{
    private Settings settings;
    private readonly TabControl tabs = new() { Dock = DockStyle.Fill };
    private readonly Label status = new() { Dock = DockStyle.Fill, AutoEllipsis = true, TextAlign = ContentAlignment.MiddleLeft, UseMnemonic = false };
    private readonly Button save = ActionButton("Сохранить");
    private readonly Button close = ActionButton("Закрыть");
    private readonly Button register = ActionButton("Зарегистрировать");
    private readonly Label protocol = Caption("");
    private readonly TextBox url = new() { Dock = DockStyle.Top, PlaceholderText = "Вставьте ссылку или выберите базу на вкладке «Базы и XML»" };
    private readonly TextBox result = Viewer();
    private readonly TextBox log = Viewer();
    private readonly CheckBox logging = new() { Text = "Вести журнал", AutoSize = true, Anchor = AnchorStyles.Left };
    private readonly TextBox platform = new() { Dock = DockStyle.Top, PlaceholderText = "Автоматический выбор установленной версии" };
    private readonly NumericUpDown timeout = new() { Minimum = 10, Maximum = 600, Width = 84 };
    private readonly DataGridView bases = Grid(("Название в 1С", 24), ("Адрес базы", 38), ("Каталог XML-выгрузки", 38));
    private readonly DataGridView servers = Grid(("Сервер 1С (Srvr)", 42), ("Адрес сервера отладки", 58));
    private CancellationTokenSource? active;
    private bool exitAfterCancel;
    private bool dirty;
    private bool registered;

    public MainForm(Settings settings)
    {
        this.settings = settings;
        SuspendLayout();
        Icon = Program.WindowIcon;
        Text = Documentation.Name + "  —  Переход в Конфигуратор";
        AutoScaleDimensions = new SizeF(96, 96);
        AutoScaleMode = AutoScaleMode.Dpi;
        StartPosition = FormStartPosition.CenterScreen;
        ClientSize = new Size(860, 520);
        MinimumSize = new Size(740, 490);
        Padding = new Padding(12);
        SizeGripStyle = SizeGripStyle.Show;
        KeyPreview = true;

        BuildNavigation();
        BuildMappings();
        BuildPlatform();
        BuildCodex();
        logging.Checked = settings.LoggingEnabled;
        logging.CheckedChanged += (_, _) => Changed();
        AddPage("Журнал", log, log, Row(logging, ActionButton("Обновить", RefreshLog),
            ActionButton("Очистить журнал", ClearLog)));
        var manual = new ManualView();
        var helpPage = new TabPage("Справка (F1)") { UseVisualStyleBackColor = true, Padding = new Padding(12) };
        helpPage.Controls.Add(manual);
        tabs.TabPages.Add(helpPage);
        tabs.SelectedIndexChanged += (_, _) =>
        {
            if (log.Visible) RefreshLog();
            if (url.Visible) RefreshRegistration();
        };
        save.Enabled = false;
        save.Click += (_, _) => SaveChanges();
        close.Click += (_, _) =>
        {
            if (active == null) Close();
            else active.Cancel();
        };
        var footer = FieldRow(status, save, close);
        footer.Dock = DockStyle.Bottom;
        footer.Padding = new Padding(0, 9, 0, 0);
        Controls.Add(tabs);
        Controls.Add(footer);
        Shown += (_, _) =>
        {
            RefreshRegistration();
            LoadBases();
            url.Focus();
        };
        KeyDown += (_, e) =>
        {
            if (e.KeyData == Keys.F1 || (tabs.SelectedTab == helpPage && e.KeyData == (Keys.Control | Keys.F)))
            {
                e.SuppressKeyPress = true;
                tabs.SelectedTab = helpPage;
                manual.FocusSearch();
                return;
            }
            if (e.KeyData != (Keys.Control | Keys.S) || active != null) return;
            e.SuppressKeyPress = true;
            SaveChanges();
        };
        ResumeLayout(true);
    }

    private void BuildNavigation()
    {
        register.Click += (_, _) =>
        {
            try
            {
                if (registered) Protocol.Uninstall();
                else Protocol.Install();
            }
            catch (Exception ex) { ShowError(ex); }
            finally { RefreshRegistration(); }
        };
        var check = ActionButton("Проверить адрес", Preview);
        var open = ActionButton("Открыть в Конфигураторе");
        open.Click += async (_, _) => await OpenLinkAsync();
        var refresh = ActionButton("Обновить кэш UUID");
        refresh.Click += async (_, _) => await OpenLinkAsync(refreshOnly: true);
        url.TextChanged += (_, _) => result.Clear();
        url.KeyDown += async (_, e) =>
        {
            if (e.KeyCode != Keys.Enter) return;
            e.SuppressKeyPress = true;
            if (e.Control) await OpenLinkAsync();
            else Preview();
        };
        AddPage("Переход", result,
            FieldRow(protocol, register),
            Caption("Ссылка  cfg1c://", 8), url,
            Row(check, open, refresh),
            Caption("Enter проверяет адрес без запуска 1С. Ctrl+Enter открывает ссылку.", 0),
            result,
            Caption("cfg1c://file/C:/Bases/Test?module=ОбщийМодуль.Обмен.Модуль", 8),
            Caption("cfg1c://server/host:1541/Test?module=Обмен&line=125&column=7&text=Проверить%20сумму", 0),
            Caption("Адрес без параметров открывает базу, module — модуль, line — строку. Для строки можно добавить &uuid=UUID объекта.", 0));
    }

    private void RefreshRegistration()
    {
        try
        {
            var state = Protocol.Inspect();
            registered = state == Registration.Portable;
            protocol.Text = state switch
            {
                Registration.Machine => "Установщик зарегистрировал cfg1c:// для всех пользователей.",
                Registration.User => "Установщик зарегистрировал cfg1c:// для текущего пользователя.",
                Registration.Portable => "Ссылки cfg1c:// открываются в этой копии Cfg1cURL.",
                Registration.Free => "Протокол cfg1c:// свободен. Регистрация действует для текущего пользователя.",
                _ => "Протокол cfg1c:// занят другим обработчиком"
            };
            register.Text = registered ? "Снять регистрацию" : "Зарегистрировать";
            register.Visible = state is not (Registration.Machine or Registration.User);
            register.Enabled = state is Registration.Free or Registration.Portable;
        }
        catch (Exception ex)
        {
            register.Enabled = false;
            protocol.Text = ex.Message;
        }
    }

    private void Preview()
    {
        try
        {
            var link = NavigationLink.Parse(url.Text.Trim());
            var saved = Settings.Load();
            var address = link.Address;
            var lines = new List<string> { "Адрес базы    " + address.Key };
            if (link.Module != null) lines.Add("Модуль    " + link.Module);
            if (link.Line != null) lines.Add($"Строка    {link.Line}      Колонка    {link.Column}");
            if (link.Uuid != null) lines.Add("UUID    " + link.Uuid);
            if (link.Text != null) lines.Add("Текст сообщения    " + link.Text);
            if (saved.XmlRoots.TryGetValue(address.Key, out var xml)) lines.Add("Выгрузка    " + xml);
            var destination = Destination.Resolve(link, saved);
            lines.Add(destination.Description);
            if (link.Module != null)
                lines.Add(address.Server is { } server
                    ? "Отладка    " + saved.ClusterEndpoint(server)
                    : "Отладка    Локальный сервер Конфигуратора");
            if (dirty) lines.Add("Показаны сохранённые настройки.");
            if (destination.Target is { } target)
            {
                lines.Add("");
                if (link.WithUuid(target) is { } ready)
                {
                    lines.Add("Ссылка с UUID для перехода без выгрузки");
                    lines.Add(ready);
                }
                else lines.Add(NavigationLink.TooLong);
            }
            result.Lines = lines.ToArray();
        }
        catch (Exception ex) { result.Text = ex.Message; }
    }

    private async Task OpenLinkAsync(bool refreshOnly = false)
    {
        if (active != null) return;
        NavigationLink link;
        try { link = NavigationLink.Parse(url.Text.Trim()); }
        catch (Exception ex) { result.Text = ex.Message; return; }
        if (dirty && (MessageBox.Show(this, "Сохранить изменения перед выполнением команды?", "Cfg1cURL",
                MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK || !SaveChanges())) return;
        using var cancel = new CancellationTokenSource();
        active = cancel;
        tabs.Enabled = false;
        close.Text = "Отменить";
        status.Text = "Ожидаю Конфигуратор…";
        result.Clear();
        try
        {
            result.Text = (await Navigator.RunAsync(link, Settings.Load(), cancel.Token, refreshOnly: refreshOnly,
                retry: reason => Navigator.PromptRetry(this, link.Address, reason),
                progress: text => status.Text = text)).Message;
        }
        catch (OperationCanceledException) { result.Text = "Операция отменена."; }
        catch (Exception ex) { result.Text = ex.Message; }
        finally
        {
            active = null;
            tabs.Enabled = true;
            close.Text = "Закрыть";
            status.Text = "";
            if (exitAfterCancel) Close();
        }
    }

    private void BuildCodex()
    {
        var feedback = Caption("");
        void Change(bool enable)
        {
            try
            {
                CodexRegistration.Change(enable);
                feedback.Text = enable ? "Обработчик и навык подключены. Перезапустите Codex." :
                    "Регистрация этой копии снята. Другие обработчики сохранены. Перезапустите Codex.";
            }
            catch (Exception ex) { ShowError(ex); }
        }
        AddPage("Codex", null,
            Caption("Установщик подключает обработчик и навык для текущего пользователя. Здесь можно повторить или отменить подключение."),
            Caption("После подключения или обновления перезапустите Codex.", 12),
            Row(ActionButton("Подключить к Codex", () => Change(true)),
                ActionButton("Отключить от Codex", () => Change(false))),
            feedback,
            Caption("В проекте 1С навык $cfg1curl поможет привязать базу. Вручную укажите каталог в «Базы и XML» и выберите Cfg1cURL в меню «Открыть».", 12),
            Caption("В чате нажмите Ctrl и щёлкните по ссылке. В Markdown откройте файл модуля и нажмите «Открыть»."),
            Caption("Пример ссылки в документе рядом с каталогом CommonModules", 12),
            new TextBox { ReadOnly = true, Dock = DockStyle.Top,
                Text = "[ОбщийМодуль.Обмен.Модуль](./CommonModules/Обмен/Ext/Module.bsl#L9C6)" },
            Caption("Файлы за пределами привязанных каталогов и файлы других типов открываются в Проводнике."));
    }

    private void BuildMappings()
    {
        bases.Columns[0].ReadOnly = true;
        AddPage("Базы и XML", bases,
            Caption("Для ссылок из Codex укажите каталог XML-выгрузки. Для обычных ссылок cfg1c:// он необязателен."),
            Caption("Примеры адресов    cfg1c://file/C:/Bases/Test    ·    cfg1c://server/host/Test"),
            bases, Row(ActionButton("Добавить адрес", () => AddRow(bases, 1)),
                ActionButton("Выбрать каталог…", BrowseRoot), ActionButton("Убрать привязку", ClearRoot),
                ActionButton("Вставить в ссылку", InsertAddress)));
        bases.CellDoubleClick += (_, e) =>
        {
            if (e.RowIndex >= 0 && e.ColumnIndex == 2) BrowseRoot();
        };
        AddPage("Серверы отладки", servers,
            Caption("По умолчанию используется сервер базы и порт 1550. Укажите здесь только исключения."),
            Caption("Пример    SERVER:2541    →    http://debug-host:2550"),
            servers, Row(ActionButton("Добавить сервер", () => AddRow(servers, 0)),
                ActionButton("Удалить", () => { if (servers.CurrentRow is { } row) RemoveRow(servers, row); })));
        foreach (var pair in settings.DebugServers) servers.Rows.Add(pair.Key, pair.Value);
    }

    private void LoadBases()
    {
        var addresses = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        try
        {
            foreach (var entry in Launcher.ReadBases().OrderBy(x => x.Title, StringComparer.CurrentCultureIgnoreCase))
            {
                var key = entry.Address.Key;
                if (!addresses.Add(key)) continue;
                var index = bases.Rows.Add(entry.Title, key, settings.XmlRoots.GetValueOrDefault(key) ?? "");
                bases.Rows[index].Cells[1].ReadOnly = true;
            }
        }
        catch (Exception ex) { ShowError(ex); }
        foreach (var pair in settings.XmlRoots)
            if (!addresses.Contains(pair.Key)) bases.Rows.Add("Своя база", pair.Key, pair.Value);
        foreach (var grid in new[] { bases, servers })
        {
            grid.CurrentCellDirtyStateChanged += (_, _) => { if (grid.IsCurrentCellDirty) Changed(); };
            grid.CellValueChanged += (_, e) => { if (e.RowIndex >= 0) Changed(); };
        }
    }

    private void BrowseRoot()
    {
        if (bases.CurrentRow is not { } row) return;
        bases.EndEdit();
        using var folder = new FolderBrowserDialog
        {
            Description = "Каталог с Configuration.xml или ConfigDumpInfo.xml",
            UseDescriptionForTitle = true,
            ShowNewFolderButton = false,
            SelectedPath = Cell(row, 2)
        };
        if (folder.ShowDialog(this) == DialogResult.OK) row.Cells[2].Value = folder.SelectedPath;
    }

    private void InsertAddress()
    {
        if (bases.CurrentRow is not { } row) return;
        bases.EndEdit();
        try
        {
            url.Text = ParseAddress(Cell(row, 1)).Key;
            tabs.SelectedIndex = 0;
            url.Focus();
            url.SelectionStart = url.TextLength;
            Preview();
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void ClearRoot()
    {
        if (bases.CurrentRow is not { } row) return;
        bases.EndEdit();
        if (row.Cells[1].ReadOnly) row.Cells[2].Value = "";
        else RemoveRow(bases, row);
    }

    private void AddRow(DataGridView grid, int column)
    {
        var row = grid.Rows[grid.Rows.Add()];
        if (grid == bases) row.Cells[0].Value = "Своя база";
        grid.CurrentCell = row.Cells[column];
        grid.Focus();
        grid.BeginEdit(true);
        Changed();
    }

    private void RemoveRow(DataGridView grid, DataGridViewRow row)
    {
        grid.CancelEdit();
        grid.Rows.Remove(row);
        Changed();
    }

    private void BuildPlatform()
    {
        platform.Text = settings.PlatformPath;
        timeout.Value = Math.Clamp(settings.TimeoutSeconds, 10, 600);
        AddPage("Платформа", null,
            Caption("Исполняемый файл Конфигуратора"),
            FieldRow(platform, ActionButton("Выбрать…", BrowsePlatform), ActionButton("Авто", platform.Clear)),
            Row(Caption("Время ожидания выгрузки и запуска, с на каждый этап", 5), timeout),
            Caption("Кэш UUID", 20),
            Caption("Для перехода на строку Cfg1cURL получает недостающие UUID автоматически. Срока действия у кэша нет."),
            Caption("Для принудительного обновления укажите базу на вкладке «Переход» и нажмите «Обновить кэш UUID»."));
        platform.TextChanged += (_, _) => Changed();
        timeout.ValueChanged += (_, _) => Changed();
    }

    private void BrowsePlatform()
    {
        using var dialog = new OpenFileDialog
        {
            Title = "Выбор платформы 1С",
            Filter = "Конфигуратор (1cv8.exe)|1cv8.exe",
            FileName = platform.TextLength == 0 ? "1cv8.exe" : platform.Text,
            RestoreDirectory = true
        };
        if (dialog.ShowDialog(this) == DialogResult.OK) platform.Text = dialog.FileName;
    }

    private static BaseAddress ParseAddress(string value)
    {
        if (value.Contains('?')) throw new ArgumentException("Введите адрес базы без параметров перехода.");
        return NavigationLink.Parse(value).Address;
    }

    private static string Cell(DataGridViewRow row, int index) => row.Cells[index].Value?.ToString()?.Trim() ?? "";

    private void Changed()
    {
        dirty = true;
        save.Enabled = true;
        status.Text = "Есть несохранённые изменения";
    }

    private bool SaveChanges()
    {
        if (!bases.EndEdit() || !servers.EndEdit()) return false;
        try
        {
            var candidate = new Settings
            {
                PlatformPath = platform.Text.Trim() is { Length: > 0 } path ? path : null,
                TimeoutSeconds = (int)timeout.Value,
                LoggingEnabled = logging.Checked,
                XmlRoots = new(StringComparer.OrdinalIgnoreCase),
                DebugServers = new(StringComparer.OrdinalIgnoreCase)
            };
            foreach (DataGridViewRow row in bases.Rows)
            {
                var root = Cell(row, 2);
                if (root == "" && (row.Cells[1].ReadOnly || Cell(row, 1) == "")) continue;
                if (root == "") throw new ArgumentException($"Выберите каталог XML для адреса в строке {row.Index + 1}.");
                if (!candidate.XmlRoots.TryAdd(ParseAddress(Cell(row, 1)).Key, root))
                    throw new ArgumentException($"Адрес базы в строке {row.Index + 1} указан дважды.");
            }
            foreach (DataGridViewRow row in servers.Rows)
            {
                var key = Cell(row, 0);
                var value = Cell(row, 1);
                if (key == "" && value == "") continue;
                if (key == "" || value == "" || !candidate.DebugServers.TryAdd(key, value))
                    throw new ArgumentException($"Проверьте строку {row.Index + 1} в таблице серверов отладки. Оба поля обязательны, сервер 1С должен быть уникальным.");
            }
            candidate.Save(settings);
            settings = candidate;
            dirty = save.Enabled = false;
            status.Text = "Настройки сохранены";
            result.Clear();
            return true;
        }
        catch (Exception ex) { ShowError(ex); return false; }
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        if (active != null)
        {
            exitAfterCancel = e.Cancel = true;
            active.Cancel();
        }
        else
        {
            bases.EndEdit();
            servers.EndEdit();
            if (dirty && e.CloseReason == CloseReason.UserClosing)
            {
                var answer = MessageBox.Show(this, "Сохранить изменения?", "Cfg1cURL", MessageBoxButtons.YesNoCancel, MessageBoxIcon.Question);
                e.Cancel = answer == DialogResult.Cancel || (answer == DialogResult.Yes && !SaveChanges());
            }
        }
        base.OnFormClosing(e);
    }

    private void ClearLog()
    {
        if (MessageBox.Show(this, "Удалить все записи журнала Cfg1cURL, включая предыдущую копию?",
            "Очистка журнала", MessageBoxButtons.YesNo, MessageBoxIcon.Question,
            MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
        try { AppLog.Clear(); }
        catch (Exception ex) { ShowError(ex); }
        RefreshLog();
    }

    private void RefreshLog()
    {
        try
        {
            var text = AppLog.Read();
            log.Text = string.IsNullOrWhiteSpace(text) ? "Журнал пока пуст." : text;
            log.SelectionStart = log.TextLength;
            log.ScrollToCaret();
        }
        catch (Exception ex) { log.Text = ex.Message; }
    }

    private void ShowError(Exception ex) =>
        MessageBox.Show(this, ex.Message, "Cfg1cURL", MessageBoxButtons.OK, MessageBoxIcon.Warning);

    private void AddPage(string title, Control? stretch, params Control[] children)
    {
        var page = new TabPage(title) { UseVisualStyleBackColor = true, Padding = new Padding(12) };
        var panel = new TableLayoutPanel { Dock = DockStyle.Fill, AutoScroll = true, ColumnCount = 1, RowCount = children.Length };
        panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        for (int i = 0; i < children.Length; i++)
        {
            var item = children[i];
            panel.RowStyles.Add(item == stretch ? new RowStyle(SizeType.Percent, 100) : new RowStyle(SizeType.AutoSize));
            panel.Controls.Add(item, 0, i);
        }
        if (stretch == null)
        {
            panel.RowCount++;
            panel.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
        }
        page.Controls.Add(panel);
        tabs.TabPages.Add(page);
    }

    private static Label Caption(string text, int top = 4) => new()
    {
        Text = text, AutoSize = true, Dock = DockStyle.Fill, UseMnemonic = false,
        TextAlign = ContentAlignment.MiddleLeft, Margin = new Padding(3, top, 3, 5)
    };

    private static Button ActionButton(string text, Action? action = null)
    {
        var button = new Button { AutoSize = true, Text = text, Padding = new Padding(8, 2, 8, 2), UseVisualStyleBackColor = true };
        if (action != null) button.Click += (_, _) => action();
        return button;
    }

    private static FlowLayoutPanel Row(params Control[] controls)
    {
        var row = new FlowLayoutPanel { AutoSize = true, Dock = DockStyle.Top, Margin = Padding.Empty };
        row.Controls.AddRange(controls);
        return row;
    }

    private static TableLayoutPanel FieldRow(Control field, params Button[] buttons)
    {
        var panel = new TableLayoutPanel { AutoSize = true, Dock = DockStyle.Top, Margin = Padding.Empty, ColumnCount = buttons.Length + 1, RowCount = 1 };
        panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        field.Dock = DockStyle.None;
        field.Anchor = AnchorStyles.Left | AnchorStyles.Right;
        panel.Controls.Add(field, 0, 0);
        for (var i = 0; i < buttons.Length; i++)
        {
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            panel.Controls.Add(buttons[i], i + 1, 0);
        }
        return panel;
    }

    private static TextBox Viewer() => new()
    {
        Dock = DockStyle.Fill, ReadOnly = true, Multiline = true, BackColor = SystemColors.Window, ScrollBars = ScrollBars.Vertical
    };

    private static DataGridView Grid(params (string Header, int Weight)[] columns)
    {
        var grid = new DataGridView
        {
            Dock = DockStyle.Fill, BorderStyle = BorderStyle.FixedSingle, BackgroundColor = SystemColors.Window,
            RowHeadersVisible = false, MultiSelect = false, SelectionMode = DataGridViewSelectionMode.FullRowSelect,
            AllowUserToAddRows = false, AllowUserToDeleteRows = false, AllowUserToResizeRows = false,
            AutoSizeRowsMode = DataGridViewAutoSizeRowsMode.DisplayedCellsExceptHeaders,
            AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
            ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode.AutoSize,
            EditMode = DataGridViewEditMode.EditOnKeystrokeOrF2, DefaultCellStyle = { Padding = new Padding(3) }
        };
        foreach (var (header, weight) in columns)
            grid.Columns.Add(new DataGridViewTextBoxColumn { HeaderText = header, FillWeight = weight, SortMode = DataGridViewColumnSortMode.Automatic });
        return grid;
    }
}
