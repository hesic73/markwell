#include "PreferencesPage.h"

#include "Icons.h"
#include "Settings.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace ot {

namespace {

constexpr int LabelWidth = 226;

QString notSupported()
{
    return QObject::tr("Not supported yet: open-typora keeps this setting but does not act on it.");
}

} // namespace

PreferencesPage::PreferencesPage(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("preferences"));
    setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Header: the title on the left, a divider and × on the right.
    auto *header = new QWidget;
    header->setObjectName(QStringLiteral("prefsHeader"));
    header->setAttribute(Qt::WA_StyledBackground);
    header->setFixedHeight(57);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(35, 0, 18, 0);
    auto *title = new QLabel(tr("Preferences"));
    title->setObjectName(QStringLiteral("prefsTitle"));
    headerLayout->addWidget(title);
    headerLayout->addStretch(1);
    auto *divider = new QWidget;
    divider->setObjectName(QStringLiteral("prefsDivider"));
    divider->setAttribute(Qt::WA_StyledBackground);
    divider->setFixedSize(1, 22);
    headerLayout->addWidget(divider);
    headerLayout->addSpacing(12);
    auto *close = new QToolButton;
    close->setObjectName(QStringLiteral("prefsClose"));
    close->setAutoRaise(true);
    close->setIconSize(QSize(22, 22));
    close->setToolTip(tr("Close (Esc)"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QToolButton::clicked, this, &PreferencesPage::closeRequested);
    headerLayout->addWidget(close);
    layout->addWidget(header);

    auto *body = new QHBoxLayout;
    body->setContentsMargins(35, 58, 0, 0);
    body->setSpacing(60);
    auto *left = new QVBoxLayout;
    left->setSpacing(20);
    m_search = new QLineEdit;
    m_search->setObjectName(QStringLiteral("prefsSearch"));
    m_search->setPlaceholderText(tr("Search for…"));
    m_search->setFixedWidth(200);
    connect(m_search, &QLineEdit::textChanged, this, &PreferencesPage::search);
    left->addWidget(m_search);
    m_nav = new QListWidget;
    m_nav->setObjectName(QStringLiteral("prefsNav"));
    m_nav->setFixedWidth(200);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setFocusPolicy(Qt::NoFocus);
    m_nav->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    left->addWidget(m_nav, 1);
    body->addLayout(left);

    m_panes = new QStackedWidget;
    auto *scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("prefsScroll"));
    scroll->setWidget(m_panes);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body->addWidget(scroll, 1);
    layout->addLayout(body, 1);

    connect(m_nav, &QListWidget::currentRowChanged, m_panes, &QStackedWidget::setCurrentIndex);
    connect(&Settings::instance(), &Settings::changed, this, &PreferencesPage::refresh);
    build();
    m_nav->setCurrentRow(0);
    setTheme(EditorTheme::github());
}

void PreferencesPage::setTheme(const EditorTheme &t)
{
    m_theme = t;
    const QColor page = t.dark ? t.sidebarBackground : QColor(0xfa, 0xfa, 0xfa);
    const QColor header = t.dark ? t.background : QColor(Qt::white);
    const QColor text = t.dark ? t.text : QColor(0x33, 0x33, 0x33);
    const QColor muted = t.dark ? t.muted : QColor(0x55, 0x55, 0x55);
    const QColor line = t.dark ? t.border.lighter(130) : QColor(0xdd, 0xdd, 0xdd);
    const QColor field = t.dark ? t.background : QColor(Qt::white);
    const QColor selected = t.dark ? t.sidebarActive.lighter(140) : QColor(0x99, 0x99, 0x99);
    const QColor button = t.dark ? t.sidebarActive : QColor(0xf4, 0xf4, 0xf4);
    // Text and the check boxes' look come from the palette; the style sheet
    // only sizes and colours what Typora draws differently from Qt.
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, page);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Base, field);
    palette.setColor(QPalette::Button, button);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Highlight, QColor(0x42, 0x8b, 0xca));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, muted);
    palette.setColor(QPalette::Disabled, QPalette::Text, muted);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, muted);
    setPalette(palette);
    QFont font = this->font();
    font.setPixelSize(13);
    setFont(font);
    const QString arrow = cachedSvg(QStringLiteral("combo-arrow-%1").arg(text.name().mid(1)),
                                    QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 6'>"
                                                   "<path d='M1 1l4 4 4-4' fill='none' stroke='%1' stroke-width='1.4' "
                                                   "stroke-linecap='round' stroke-linejoin='round'/></svg>")
                                        .arg(text.name()));
    setStyleSheet(QStringLiteral(
                      "#preferences, #prefsScroll, #prefsScroll > QWidget > QWidget, QWidget#prefsPane { background: %1; }"
                      // The window's own style sheet would otherwise give labels the application's text colour.
                      "#preferences QLabel, #preferences QCheckBox, #preferences QRadioButton { color: %3; }"
                      "#preferences QLabel:disabled, #preferences QCheckBox:disabled, #preferences QRadioButton:disabled"
                      " { color: %4; }"
                      "QWidget#prefsHeader { background: %2; border-bottom: 1px solid %5; }"
                      "QLabel#prefsTitle { font-size: 17px; }"
                      "QWidget#prefsDivider { background: %5; }"
                      "QLabel#prefsPaneTitle { font-size: 24px; }"
                      "QLabel#prefsLabel { font-weight: bold; }"
                      "QLabel#prefsNote { color: %4; font-size: 12px; }"
                      "QLineEdit#prefsSearch { background: %6; color: %3; border: 1px solid %5; padding: 4px 9px; font-size: 12px; }"
                      "QListWidget#prefsNav { background: transparent; color: %3; outline: 0; }"
                      "QListWidget#prefsNav::item { height: 35px; padding-left: 11px; border: none; }"
                      "QListWidget#prefsNav::item:selected { background: %7; color: white; }"
                      "QListWidget#prefsNav::item:hover:!selected { background: %8; }"
                      "#preferences QComboBox, #preferences QLineEdit#prefsField, #preferences QPlainTextEdit {"
                      " background: %6; color: %3; border: 1px solid %5; padding: 2px 6px; font-size: 12px; }"
                      "#preferences QComboBox { min-height: 18px; }"
                      "#preferences QComboBox::drop-down { border: none; width: 20px; }"
                      "#preferences QComboBox::down-arrow { image: url(%9); width: 10px; height: 6px; }"
                      "#preferences QComboBox:disabled, #preferences QLineEdit#prefsField:disabled { color: %4; }"
                      "#preferences QPushButton { background: %8; color: %3; border: 1px solid %5; padding: 7px 12px;"
                      " font-size: 12px; }"
                      "#preferences QPushButton:hover { background: %5; }"
                      "#preferences QPushButton:disabled { color: %4; }")
                      .arg(page.name(), header.name(), text.name(), muted.name(), line.name(), field.name(),
                           selected.name(), button.name(), arrow));
    if (auto *close = findChild<QToolButton *>(QStringLiteral("prefsClose")))
        close->setIcon(menuIcon(QStringLiteral("close"), text, 22));
}

void PreferencesPage::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        if (!m_search->text().isEmpty())
            m_search->clear();
        else
            emit closeRequested();
        return;
    }
    QWidget::keyPressEvent(event);
}

QStringList PreferencesPage::paneTitles() const
{
    return m_titles;
}

void PreferencesPage::showPane(const QString &title)
{
    const int index = int(m_titles.indexOf(title));
    if (index >= 0)
        m_nav->setCurrentRow(index);
}

QString PreferencesPage::currentPane() const
{
    return m_titles.value(m_nav->currentRow());
}

void PreferencesPage::search(const QString &text)
{
    // Rows whose words match stay; panes with none left drop out of the list.
    const QString needle = text.trimmed();
    QList<int> matches(m_titles.size(), 0);
    for (const Row &row : std::as_const(m_rows)) {
        const bool match = needle.isEmpty() || row.text.contains(needle, Qt::CaseInsensitive)
            || m_titles[row.pane].contains(needle, Qt::CaseInsensitive);
        row.widget->setVisible(match);
        matches[row.pane] += match ? 1 : 0;
    }
    int first = -1;
    for (int i = 0; i < m_titles.size(); ++i) {
        m_nav->item(i)->setHidden(matches[i] == 0);
        if (matches[i] > 0 && first < 0)
            first = i;
    }
    if (first >= 0 && (m_nav->currentRow() < 0 || m_nav->item(m_nav->currentRow())->isHidden()))
        m_nav->setCurrentRow(first);
}

QWidget *PreferencesPage::addPane(const QString &title)
{
    auto *pane = new QWidget;
    pane->setObjectName(QStringLiteral("prefsPane"));
    m_paneLayout = new QVBoxLayout(pane);
    m_paneLayout->setContentsMargins(0, 0, 40, 60);
    m_paneLayout->setSpacing(0);
    auto *heading = new QLabel(title);
    heading->setObjectName(QStringLiteral("prefsPaneTitle"));
    m_paneLayout->addWidget(heading);
    m_paneLayout->addSpacing(32);
    m_panes->addWidget(pane);
    m_titles.append(title);
    m_nav->addItem(title);
    return pane;
}

QVBoxLayout *PreferencesPage::addRow(const QString &label, const QString &note)
{
    if (m_currentRow)
        m_paneLayout->addSpacing(0);
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 34);
    layout->setSpacing(0);
    auto *labels = new QVBoxLayout;
    labels->setSpacing(6);
    auto *name = new QLabel(label);
    name->setObjectName(QStringLiteral("prefsLabel"));
    labels->addWidget(name);
    if (!note.isEmpty()) {
        auto *small = new QLabel(note);
        small->setObjectName(QStringLiteral("prefsNote"));
        small->setWordWrap(true);
        labels->addWidget(small);
    }
    labels->addStretch(1);
    auto *labelBox = new QWidget;
    labelBox->setFixedWidth(LabelWidth);
    labelBox->setLayout(labels);
    labels->setContentsMargins(0, 0, 16, 0);
    layout->addWidget(labelBox);
    auto *controls = new QVBoxLayout;
    controls->setSpacing(10);
    layout->addLayout(controls, 1);
    layout->addStretch(0);
    row->setMaximumWidth(LabelWidth + 560);
    m_paneLayout->addWidget(row);
    m_rows.append({row, label + QLatin1Char(' ') + note, int(m_titles.size()) - 1});
    m_currentRow = row;
    return controls;
}

void PreferencesPage::markSupport(QWidget *control, const char *key)
{
    const Settings::Definition *d = Settings::definition(QLatin1StringView(key));
    if (d && !d->implemented) {
        control->setEnabled(false);
        control->setToolTip(notSupported());
    }
}

void PreferencesPage::addCheck(QBoxLayout *row, const char *key, const QString &text)
{
    auto *box = new QCheckBox(text);
    box->setChecked(Settings::instance().flag(key));
    connect(box, &QCheckBox::toggled, this, [key](bool on) { Settings::instance().setValue(key, on); });
    m_refreshers.insert(QString::fromLatin1(key), [box, key] {
        const QSignalBlocker blocker(box);
        box->setChecked(Settings::instance().flag(key));
    });
    markSupport(box, key);
    row->addWidget(box);
    m_rows.last().text += QLatin1Char(' ') + text;
}

void PreferencesPage::addCombo(QBoxLayout *row, const char *key, const QList<QPair<QString, QVariant>> &items,
                               const QString &label)
{
    auto *combo = new QComboBox;
    for (const auto &[text, value] : items) {
        combo->addItem(text, value);
        m_rows.last().text += QLatin1Char(' ') + text;
    }
    const auto select = [combo, key] {
        const QSignalBlocker blocker(combo);
        const QVariant value = Settings::instance().value(key);
        int index = 0;
        for (int i = 0; i < combo->count(); ++i) {
            if (combo->itemData(i).toString() == value.toString())
                index = i;
        }
        combo->setCurrentIndex(index);
    };
    select();
    connect(combo, &QComboBox::activated, this, [combo, key](int index) {
        Settings::instance().setValue(key, combo->itemData(index));
    });
    m_refreshers.insert(QString::fromLatin1(key), select);
    markSupport(combo, key);
    if (label.isEmpty()) {
        combo->setMinimumWidth(300);
        row->addWidget(combo);
        return;
    }
    auto *line = new QHBoxLayout;
    auto *name = new QLabel(label);
    name->setFixedWidth(190);
    line->addWidget(name);
    line->addWidget(combo, 1);
    name->setEnabled(combo->isEnabled());
    row->addLayout(line);
    m_rows.last().text += QLatin1Char(' ') + label;
}

void PreferencesPage::addRadios(QBoxLayout *row, const char *key, const QList<QPair<QString, QVariant>> &items)
{
    auto *line = new QHBoxLayout;
    line->setSpacing(40);
    auto *group = new QButtonGroup(this);
    QList<QRadioButton *> buttons;
    for (const auto &[text, value] : items) {
        auto *button = new QRadioButton(text);
        button->setMinimumWidth(170);
        group->addButton(button);
        buttons.append(button);
        line->addWidget(button);
        markSupport(button, key);
        connect(button, &QRadioButton::toggled, this, [key, value](bool on) {
            if (on)
                Settings::instance().setValue(key, value);
        });
        m_rows.last().text += QLatin1Char(' ') + text;
    }
    line->addStretch(1);
    const auto select = [buttons, items, key] {
        const QVariant value = Settings::instance().value(key);
        for (int i = 0; i < buttons.size(); ++i) {
            const QSignalBlocker blocker(buttons[i]);
            buttons[i]->setChecked(items[i].second.toString() == value.toString());
        }
    };
    select();
    m_refreshers.insert(QString::fromLatin1(key), select);
    row->addLayout(line);
}

QLineEdit *PreferencesPage::addField(QBoxLayout *row, const char *key, const QString &placeholder, const QString &label)
{
    auto *field = new QLineEdit(Settings::instance().text(key));
    field->setObjectName(QStringLiteral("prefsField"));
    field->setPlaceholderText(placeholder);
    connect(field, &QLineEdit::textEdited, this, [key](const QString &text) { Settings::instance().setValue(key, text); });
    m_refreshers.insert(QString::fromLatin1(key), [field, key] {
        if (field->text() != Settings::instance().text(key))
            field->setText(Settings::instance().text(key));
    });
    markSupport(field, key);
    if (label.isEmpty()) {
        row->addWidget(field);
    } else {
        auto *line = new QHBoxLayout;
        auto *name = new QLabel(label);
        name->setFixedWidth(190);
        line->addWidget(name);
        line->addWidget(field, 1);
        name->setEnabled(field->isEnabled());
        row->addLayout(line);
        m_rows.last().text += QLatin1Char(' ') + label;
    }
    return field;
}

void PreferencesPage::addNumber(QBoxLayout *row, const char *key, int minimum, int maximum, const QString &label,
                                const QString &suffix, bool resetButton)
{
    auto *line = new QHBoxLayout;
    line->setSpacing(8);
    if (!label.isEmpty()) {
        auto *name = new QLabel(label);
        // Lined up with the labels of combo boxes, unless it reads as part of a sentence.
        if (!label.endsWith(QLatin1Char(':')))
            name->setFixedWidth(182);
        line->addWidget(name);
    }
    auto *field = new QLineEdit(QString::number(Settings::instance().number(key)));
    field->setObjectName(QStringLiteral("prefsField"));
    field->setValidator(new QIntValidator(minimum, maximum, field));
    field->setFixedWidth(60);
    connect(field, &QLineEdit::textEdited, this, [field, key, minimum, maximum](const QString &text) {
        bool ok = false;
        const int value = text.toInt(&ok);
        if (ok && value >= minimum && value <= maximum)
            Settings::instance().setValue(key, value);
        Q_UNUSED(field);
    });
    m_refreshers.insert(QString::fromLatin1(key), [field, key] {
        const QString text = QString::number(Settings::instance().number(key));
        if (field->text() != text)
            field->setText(text);
    });
    markSupport(field, key);
    line->addWidget(field);
    if (!suffix.isEmpty())
        line->addWidget(new QLabel(suffix));
    if (resetButton) {
        auto *reset = new QPushButton(tr("Reset to Default"));
        connect(reset, &QPushButton::clicked, this, [key] { Settings::instance().reset(key); });
        line->addSpacing(8);
        line->addWidget(reset);
    }
    line->addStretch(1);
    row->addLayout(line);
    m_rows.last().text += QLatin1Char(' ') + label + QLatin1Char(' ') + suffix;
}

void PreferencesPage::addText(QBoxLayout *row, const char *key, const QString &label)
{
    auto *line = new QHBoxLayout;
    auto *name = new QLabel(label);
    name->setFixedWidth(190);
    name->setTextFormat(Qt::PlainText);
    name->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    line->addWidget(name);
    auto *edit = new QPlainTextEdit(Settings::instance().text(key));
    edit->setFixedHeight(80);
    connect(edit, &QPlainTextEdit::textChanged, this,
            [edit, key] { Settings::instance().setValue(key, edit->toPlainText()); });
    m_refreshers.insert(QString::fromLatin1(key), [edit, key] {
        if (edit->toPlainText() != Settings::instance().text(key)) {
            const QSignalBlocker blocker(edit);
            edit->setPlainText(Settings::instance().text(key));
        }
    });
    markSupport(edit, key);
    line->addWidget(edit, 1);
    row->addLayout(line);
    m_rows.last().text += QLatin1Char(' ') + label;
}

QWidget *PreferencesPage::addButton(QBoxLayout *row, const QString &text, std::function<void()> slot)
{
    auto *line = new QHBoxLayout;
    auto *button = new QPushButton(text);
    connect(button, &QPushButton::clicked, this, [slot = std::move(slot)] { slot(); });
    line->addWidget(button);
    line->addStretch(1);
    row->addLayout(line);
    m_rows.last().text += QLatin1Char(' ') + text;
    return button;
}

void PreferencesPage::addHint(QBoxLayout *row, const QString &text)
{
    auto *hint = new QLabel(text);
    hint->setObjectName(QStringLiteral("prefsNote"));
    hint->setWordWrap(true);
    row->addWidget(hint);
}

void PreferencesPage::refresh(const QString &key)
{
    const QList<std::function<void()>> refreshers = m_refreshers.values(key);
    for (const std::function<void()> &refresher : refreshers)
        refresher();
}

void PreferencesPage::build()
{
    using namespace pref;
    using Items = QList<QPair<QString, QVariant>>;
    QVBoxLayout *row = nullptr;

    // ---- Files
    addPane(tr("Files"));
    row = addRow(tr("On Launch"));
    addCombo(row, OnLaunch,
             Items{{tr("Open new file"), QStringLiteral("new")},
                   {tr("Restore last closed folder"), QStringLiteral("folder")},
                   {tr("Restore last closed file"), QStringLiteral("file")},
                   {tr("Open custom folder"), QStringLiteral("custom")}});
    {
        auto *line = new QHBoxLayout;
        QLineEdit *folder = addField(row, LaunchFolder, tr("Folder to open on launch"));
        row->removeWidget(folder);
        line->addWidget(folder, 1);
        auto *choose = new QPushButton(tr("Choose…"));
        connect(choose, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getExistingDirectory(this, tr("Open on Launch"),
                                                                   Settings::instance().text(LaunchFolder));
            if (!path.isEmpty()) {
                Settings::instance().setValue(LaunchFolder, path);
                Settings::instance().setValue(OnLaunch, QStringLiteral("custom"));
            }
        });
        line->addWidget(choose);
        row->addLayout(line);
        const auto enable = [folder, choose] {
            const bool custom = Settings::instance().text(OnLaunch) == QLatin1String("custom");
            folder->setEnabled(custom);
            choose->setEnabled(custom);
        };
        enable();
        m_refreshers.insert(QString::fromLatin1(OnLaunch), enable);
    }
    row = addRow(tr("Outline"));
    addCheck(row, CollapsibleOutline, tr("Collapsible Outline on Left Panel"));
    row = addRow(tr("Save & Recover"));
    addCheck(row, AutoSave, tr("Auto Save"));
    addCheck(row, SaveOnSwitch, tr("Save without asking when switch files on side panel"));
    row = addRow(tr("Recent Locations"));
    addCheck(row, RecordRecent, tr("Record recent files and folders"));
    addButton(row, tr("Clear Recent Folders and Files"), [] { Settings::instance().remove(Recent); });

    // ---- Editor
    addPane(tr("Editor"));
    row = addRow(tr("Indent Size on Save"), tr("only apply to quotes and lists created from menu bar or hybrid view"));
    addCombo(row, IndentSize, Items{{QStringLiteral("2"), 2}, {QStringLiteral("4"), 4}});
    addCheck(row, PrettyIndent, tr("Pretty indentation"));
    row = addRow(tr("Auto Pair"));
    addCheck(row, AutoPairBrackets, tr("Auto pair brackets and quotes"));
    addCheck(row, AutoPairMarkdown, tr("Auto pair common Markdown syntax"));
    row = addRow(tr("Live Rendering"));
    addCheck(row, SourceOnFocus, tr("Display source for simple blocks (including headings, etc.) on focus"));
    row = addRow(tr("Default Copy Behavior"), tr("(Ctrl+C)"));
    addCheck(row, CopyPlainSource, tr("Copy Markdown source as plain text"));
    addCheck(row, CopyWholeLine, tr("Copy or cut the whole lines that have cursors on them, if there is no selection"));
    row = addRow(tr("Default Line Ending"), tr("Line ending for new file"));
    addRadios(row, LineEnding, Items{{tr("LF (Unix Style)"), QStringLiteral("lf")},
                                     {tr("CRLF (Windows Style)"), QStringLiteral("crlf")}});
    row = addRow(tr("Typewriter Mode"));
    addCheck(row, TypewriterCentered, tr("Always keep caret in middle of screen when typewriter mode is enabled"));
    addButton(row, tr("Turn off Typewriter / Focus Mode"), [this] { emit turnOffModesRequested(); });

    // ---- Image
    addPane(tr("Image"));
    row = addRow(tr("When Insert…"));
    addCombo(row, ImageInsert,
             Items{{tr("No special action"), QStringLiteral("none")},
                   {tr("Copy image to current folder (./)"), QStringLiteral("folder")},
                   {tr("Copy image to ./assets folder"), QStringLiteral("assets")},
                   {tr("Copy image to ./${filename}.assets folder"), QStringLiteral("named")},
                   {tr("Copy image to custom folder"), QStringLiteral("custom")}});
    {
        QLineEdit *folder = addField(row, ImageFolder, tr("Folder, relative to the document or absolute"));
        const auto enable = [folder] {
            folder->setEnabled(Settings::instance().text(ImageInsert) == QLatin1String("custom"));
        };
        enable();
        m_refreshers.insert(QString::fromLatin1(ImageInsert), enable);
    }
    addCheck(row, ImageApplyLocal, tr("Apply above rules to local images"));
    addCheck(row, ImageApplyOnline, tr("Apply above rules to online images"));
    addHint(row, tr("Pasted pictures are always saved: next to the document in ./assets unless a rule above says "
                    "where."));
    row = addRow(tr("Preferred Image Syntax"));
    addCheck(row, ImageRelative, tr("Use relative path if possible"));
    addCheck(row, ImageDotSlash, tr("Add ./ for relative path"));
    addCheck(row, ImageEscape, tr("Auto escape image URL when insert"));
    {
        auto *dotSlash = m_rows.last().widget->findChildren<QCheckBox *>().value(1);
        const auto enable = [dotSlash] { dotSlash->setEnabled(Settings::instance().flag(ImageRelative)); };
        enable();
        m_refreshers.insert(QString::fromLatin1(ImageRelative), enable);
    }

    // ---- Markdown: most of these are not acted on yet, apart from MathNumbering.
    addPane(tr("Markdown"));
    m_paneLayout->insertWidget(1, new QLabel(tr("(Disabled options are kept, but not supported by the editor yet.)")));
    row = addRow(tr("Syntax Preference"), tr("only apply to quotes and lists created from menu bar or hybrid view"));
    addCheck(row, StrictMode, tr("Strict Mode"));
    addCombo(row, HeadingStyle, Items{{tr("atx (#)"), QStringLiteral("atx")}, {tr("setext (===)"), QStringLiteral("setext")}},
             tr("Heading Style"));
    addCombo(row, BulletMarker, Items{{QStringLiteral("-"), QStringLiteral("-")}, {QStringLiteral("*"), QStringLiteral("*")},
                                      {QStringLiteral("+"), QStringLiteral("+")}},
             tr("Unordered List"));
    addCombo(row, OrderedStyle, Items{{QStringLiteral("1. ··· 2. ··· 3. ···"), QStringLiteral("increment")},
                                      {QStringLiteral("1. ··· 1. ··· 1. ···"), QStringLiteral("same")}},
             tr("Ordered List"));
    row = addRow(tr("Syntax Support"));
    addCheck(row, AutoLinks, tr("Auto Links (e.g: https://typora.io)"));
    addCheck(row, InlineMath, tr("Inline Math (e.g: $\\LaTeX$)"));
    addCheck(row, CodeMath, tr("Code Block Math (```math code block)"));
    addCheck(row, Subscript, tr("Subscript (e.g: H~2~O)"));
    addCheck(row, Superscript, tr("Superscript (e.g: X^2^)"));
    addCheck(row, Highlight, tr("Highlight (e.g: ==key==)"));
    addCheck(row, Alerts, tr("Github Style Alert"));
    row = addRow(tr("Smart Punctuation"));
    addCombo(row, SmartPunctuation,
             Items{{tr("Convert on Input"), QStringLiteral("input")},
                   {tr("Convert on Rendering"), QStringLiteral("render")},
                   {tr("Disabled"), QStringLiteral("off")}});
    addCheck(row, SmartQuotes, tr("Smart Quotes"));
    addCheck(row, SmartDashes, tr("Smart Dashes"));
    row = addRow(tr("Code Fences"));
    addCheck(row, CodeLineNumbers, tr("Display line numbers for code fences"));
    addCheck(row, CodeWrap, tr("Auto wrap long lines"));
    addCheck(row, CodeShiftTab, tr("Use Shift+Tab to auto indent selected code"));
    addCombo(row, CodeIndent, Items{{QStringLiteral("2"), 2}, {QStringLiteral("4"), 4}, {QStringLiteral("8"), 8}},
             tr("Indent Size for Code"));
    addField(row, CodeLanguage, tr("(None)"), tr("Default Code Language"));
    row = addRow(tr("Math"));
    addCheck(row, MathLineBreak, tr("Apply Line Break at \\\\ and \\newline"));
    addCombo(row, MathNumbering, Items{{tr("No Automatic Equation Numbering"), false}, {tr("Number All Equations"), true}},
             tr("Auto Numbering Math Equations"));
    addCombo(row, MathExport, Items{{tr("Use Rendered SVG"), QStringLiteral("svg")}, {tr("Use MathML"), QStringLiteral("mathml")}},
             tr("When copy / export as HTML"));
    row = addRow(tr("Whitespace / Line Break"));
    addCheck(row, FirstLineIndent, tr("Indent first line of paragraphs"));
    addCheck(row, VisibleBreaks, tr("Visible <br/>"));
    addCheck(row, PreserveBreaks, tr("Preserve single line break"));

    // ---- Export
    addPane(tr("Export"));
    QList<QPair<QString, QVariant>> themes{{tr("Current Theme"), QString()}};
    for (const QString &name : EditorTheme::names())
        themes.append({name, name});
    row = addRow(tr("PDF"));
    addCombo(row, PdfPaper,
             Items{{QStringLiteral("A4"), QStringLiteral("A4")}, {QStringLiteral("A3"), QStringLiteral("A3")},
                   {QStringLiteral("A5"), QStringLiteral("A5")}, {QStringLiteral("B5"), QStringLiteral("B5")},
                   {QStringLiteral("Letter"), QStringLiteral("Letter")}, {QStringLiteral("Legal"), QStringLiteral("Legal")}},
             tr("Paper Size"));
    addNumber(row, PdfMargin, 0, 60, tr("Margin"), tr("mm"));
    addCombo(row, PdfTheme, themes, tr("Theme"));
    addCheck(row, PdfPageBreak, tr("Page Break Between Top Headings"));
    addField(row, PdfHeader, tr("None"), tr("Header"));
    addField(row, PdfFooter, tr("None"), tr("Footer"));
    addHint(row, tr("Header and footer may use ${title}, ${author}, ${date}, ${pageNo} and ${pageCount}."));
    addField(row, PdfAuthor, tr("Empty"), tr("Author"));
    row = addRow(tr("HTML"));
    addCheck(row, HtmlOutline, tr("Include Outline Sidebar"));
    addCombo(row, HtmlTheme, themes, tr("Theme"));
    addText(row, HtmlHead, tr("Append in <head />"));
    addText(row, HtmlBody, tr("Append in <body />"));
    row = addRow(tr("After Export"));
    addCheck(row, OpenExportedFolder, tr("Open exported file location"));
    addCheck(row, OpenExportedFile, tr("Open exported file"));

    // ---- Appearance
    addPane(tr("Appearance"));
    row = addRow(tr("Font Size"));
    addRadios(row, FontSizeAuto, Items{{tr("Auto ( Recommended )"), true}, {tr("Customized"), false}});
    addNumber(row, FontSize, 8, 48, QString(), tr("px"));
    {
        QWidget *rowWidget = m_rows.last().widget;
        const QList<QLineEdit *> fields = rowWidget->findChildren<QLineEdit *>();
        QLineEdit *size = fields.value(0);
        const auto enable = [size] { size->setEnabled(!Settings::instance().flag(FontSizeAuto)); };
        enable();
        m_refreshers.insert(QString::fromLatin1(FontSizeAuto), enable);
    }
    row = addRow(tr("Zoom"));
    {
        Items zooms;
        for (const int percent : {50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 175, 200, 250, 300})
            zooms.append({QStringLiteral("%1%").arg(percent), QString::number(percent / 100.0)});
        addCombo(row, Zoom, zooms);
        addButton(row, tr("Reset to Default"), [] { Settings::instance().setValue(Zoom, 1.0); });
    }
    addCheck(row, WheelZoom, tr("Zoom when using mouse wheel and holding Ctrl key"));
    row = addRow(tr("Status Bar"));
    addCheck(row, StatusBar, tr("Show status bar"));
    row = addRow(tr("Word Count"));
    addNumber(row, ReadingSpeed, 50, 2000, tr("Reading Speed:"), tr("words / min"), true);
    row = addRow(tr("Themes"));
    QList<QPair<QString, QVariant>> names;
    for (const QString &name : EditorTheme::names())
        names.append({name, name});
    addCombo(row, Theme, names, tr("Theme"));
    addCheck(row, SeparateDarkTheme, tr("Use separate theme in dark mode"));
    addCombo(row, DarkTheme, names, tr("Theme in Dark Mode"));

    // ---- General
    addPane(tr("General"));
    row = addRow(tr("Language"), tr("(applied after restart)"));
    addCombo(row, Language, Items{{tr("System Language"), QString()}});
    row = addRow(tr("Dialogs"));
    addButton(row, tr("Reset All Dialog Warnings"), [] { Settings::instance().resetNotices(); });

    for (int i = 0; i < m_panes->count(); ++i) {
        auto *layout = qobject_cast<QVBoxLayout *>(m_panes->widget(i)->layout());
        layout->addStretch(1);
    }
}

} // namespace ot
