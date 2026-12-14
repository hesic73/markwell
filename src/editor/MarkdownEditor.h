#pragma once

#include "BlockRenderer.h"
#include "Document.h"
#include "EditorTheme.h"

#include <QAbstractScrollArea>
#include <QBasicTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QRegularExpression>

#include <functional>
#include <memory>

class QMenu;
class QMimeData;

namespace ot {

class CodeLanguageField;
class ImageStore;
class TableToolBar;

/// A place in the document: a block and an offset into its Markdown text.
struct Pos {
    int block = 0;
    int offset = 0;
    friend bool operator==(const Pos &, const Pos &) = default;
    friend auto operator<=>(const Pos &a, const Pos &b)
    {
        if (a.block != b.block)
            return a.block <=> b.block;
        return a.offset <=> b.offset;
    }
};

/// The editor: Markdown shown as formatted text, edited in place. The block
/// with the caret shows the syntax of whatever construct the caret stands in,
/// and only that, as Typora does.
class MarkdownEditor : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit MarkdownEditor(QWidget *parent = nullptr);
    ~MarkdownEditor() override;

    void setMarkdown(const QString &markdown);
    QString markdown() const;
    const QList<Block> &blocks() const { return m_blocks; }

    /// Folder that relative picture paths are read from.
    void setBaseDir(const QString &dir);
    QString baseDir() const { return m_baseDir; }

    void setTheme(const EditorTheme &theme);
    const EditorTheme &theme() const { return m_theme; }
    void setZoom(qreal zoom);
    qreal zoom() const { return m_zoom; }
    void setFocusMode(bool on);
    bool focusMode() const { return m_focusMode; }
    void setTypewriterMode(bool on);
    bool typewriterMode() const { return m_typewriter; }

    bool isModified() const { return m_revision != m_savedRevision; }
    /// Marks the current state as saved.
    void markSaved();
    /// Marks the document dirty without changing it, so a change that lives
    /// outside the text (the file's line endings) is still offered for saving.
    void markModified();

    struct Heading {
        int block = 0;
        int level = 1;
        QString title;
    };
    QList<Heading> headings() const { return headingsOf(m_blocks); }
    static QList<Heading> headingsOf(const QList<Block> &blocks);
    /// Counts as Typora shows them: words of the text (each CJK character one
    /// word), characters and lines of the Markdown source.
    static int wordCountOf(const QList<Block> &blocks);
    static int characterCountOf(const QList<Block> &blocks);
    static int lineCountOf(const QList<Block> &blocks);
    void goToBlock(int block);
    int caretBlock() const { return m_caret.block; }

    /// The caret as an offset into markdown(), for switching to source mode and back.
    int caretOffset() const;
    void setCaretOffset(int offset);

    Pos caret() const { return m_caret; }
    Pos anchor() const { return m_anchor; }
    void setCaret(Pos caret, Pos anchor);
    void setCaret(Pos caret) { setCaret(caret, caret); }
    bool hasSelection() const { return m_caret != m_anchor; }
    QString selectedMarkdown() const;

    // Editing
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    void undo();
    void redo();
    void cut();
    /// Copies the selection as Markdown, and as formatted text for other applications.
    void copy();
    void copyAsMarkdown();
    void paste();
    void pastePlain();
    void selectAll();
    void selectWord();
    void selectLine();
    /// Selects the blocks the selection touches, each in full.
    void selectBlock();
    void deleteSelection();
    void deleteWord();
    void deleteLine();
    void deleteBlock();
    /// Inserts Markdown at the caret, parsing what it holds into blocks.
    void insertMarkdown(const QString &markdown);
    /// Types text at the caret, as if from the keyboard.
    void typeText(const QString &text);

    // Format menu
    void toggleBold() { toggleWrap(QStringLiteral("**"), InlineType::Strong); }
    void toggleItalic() { toggleWrap(QStringLiteral("*"), InlineType::Emph); }
    void toggleStrike() { toggleWrap(QStringLiteral("~~"), InlineType::Strike); }
    void toggleHighlight() { toggleWrap(QStringLiteral("=="), InlineType::Highlight); }
    void toggleCode() { toggleWrap(QStringLiteral("`"), InlineType::Code); }
    void toggleInlineMath() { toggleWrap(QStringLiteral("$"), InlineType::Math); }
    void toggleUnderline();
    void insertLink();
    void insertImage(const QString &path = {});
    void clearFormat();
    /// Wraps the selection in an HTML comment, or removes one that is already there.
    void toggleComment();
    /// The address of the link the caret stands in, empty when there is none.
    QString linkAddressAtCaret() const;
    /// Replaces the link the caret stands in with its text.
    void removeLink();

    // Paragraph menu
    void setHeading(int level);
    void promoteHeading(int delta);
    void toggleQuote();
    void toggleList(bool ordered, bool task = false);
    void insertTable(int rows = 2, int columns = 3);
    void insertCodeBlock(const QString &language = {});
    void insertMathBlock();
    void insertRule();
    void insertParagraph(bool after);
    void insertFootnote();
    void insertLinkReference();
    void insertTableOfContents();
    void insertFrontMatter();
    /// Turns a code or math block back into a paragraph of its contents.
    void blockToParagraph();
    void indentList(bool deeper);
    /// Turns the caret's paragraphs into a GitHub alert quote: `> [!NOTE]`.
    void insertAlert(const QString &kind);
    /// -1 toggles, 0 clears the box, 1 checks it. A plain line becomes a task.
    void setTaskStatus(int status);

    // Tables
    bool inTable() const;
    void tableInsertRow(bool below);
    void tableInsertColumn(bool right);
    void tableDeleteRow();
    void tableDeleteColumn();
    void tableAlign(Align align);
    void formatTable(int block);
    void tableMoveRow(int delta);
    void tableMoveColumn(int delta);
    void tableDelete();
    void copyTable();
    /// Adds or removes rows (the header counts as one) at the bottom and columns at the right.
    void tableResize(int rows, int columns);
    /// The caret's table: columns by rows, the header row included; empty outside tables.
    QSize tableSize() const;
    Align tableColumnAlign() const;
    /// Fills the menu of the table toolbar's "More Actions" button; when not
    /// set, the editor puts its own table commands in it.
    void setTableMenuBuilder(std::function<void(QMenu *)> builder) { m_tableMenu = std::move(builder); }
    void fillTableMenu(QMenu *menu);

    /// Sets the language of the code block with the caret, in its opening fence.
    void setCodeLanguage(const QString &language);

    /// When on (the default), a picture left where it is is written relative to
    /// the document. Preferences › Image turns this off.
    void setPreferRelativeImagePaths(bool on) { m_preferRelativeImages = on; }
    bool preferRelativeImagePaths() const { return m_preferRelativeImages; }

    /// Automatic numbering of unstarred display math environments (equation, align,
    /// gather, multline, eqnarray). Off by default, matching Typora.
    void setAutoNumberMath(bool on);
    bool autoNumberMath() const { return m_autoNumberMath; }
    /// Starting equation number assigned to `block` (0 when auto-numbering is off
    /// or the block consumes no automatic numbers).
    int mathNumberForBlock(int block) const;
    /// Document-wide label → displayed tag text map built from display math blocks.
    const MathLabels &mathLabels() const { return m_mathLabels; }

    // Find and replace
    struct FindOptions {
        bool caseSensitive = false;
        bool wholeWord = false;
        bool regex = false;
    };
    void setSearch(const QString &text, const FindOptions &options);
    /// Selects the next match from the caret; returns false when there is none.
    bool findNext(bool backwards = false);
    bool replaceCurrent(const QString &replacement);
    int replaceAll(const QString &replacement);
    int matchCount() const;

    int wordCount() const;
    int selectionWordCount() const;
    int characterCount() const;
    int lineCount() const;

    /// Saves a pasted picture and returns the path to write in the Markdown;
    /// empty when it could not be saved.
    using ImageSaver = std::function<QString(const QImage &)>;
    void setImageSaver(ImageSaver saver) { m_imageSaver = std::move(saver); }
    /// Turns a picture file into the path to write in the Markdown (copying it when asked to).
    using ImagePathMapper = std::function<QString(const QString &)>;
    void setImagePathMapper(ImagePathMapper mapper) { m_imagePathMapper = std::move(mapper); }

    /// Fills the context menu; the point is where it was asked for, in viewport coordinates.
    void setContextMenuBuilder(std::function<void(QMenu *, const QPoint &)> builder) { m_contextMenu = std::move(builder); }
    /// Turns Markdown into HTML for the clipboard, so that a copy pastes formatted elsewhere.
    void setHtmlForCopy(std::function<QString(const QString &)> converter) { m_htmlForCopy = std::move(converter); }

    /// What stands at the caret, for menus.
    BlockKind caretKind() const { return m_blocks[m_caret.block].kind; }
    /// 1..6 in a heading, 0 in a paragraph, -1 elsewhere.
    int caretHeadingLevel() const;
    /// The link at a point of the viewport, empty when none.
    QString linkAt(const QPoint &viewportPoint);

    /// Lays out the document at a width for printing: every block, not edited.
    std::vector<std::unique_ptr<RenderedBlock>> renderForPrint(qreal width, const EditorTheme &theme) const;
    /// Paints one rendered block with its decorations, at the painter's origin.
    static void paintRendered(QPainter &painter, const RenderedBlock &block, const EditorTheme &theme,
                              const QRectF &clip, qreal zoom);
    /// The gap between two blocks, for print layout.
    static qreal gapBetween(const Block &a, const RenderedBlock &ra, const Block &b, const RenderedBlock &rb, qreal zoom);

    ImageStore *imageStore() const { return m_images; }

signals:
    void contentChanged();
    void modificationChanged(bool modified);
    void caretMoved();
    void linkActivated(const QString &href);
    void zoomRequested(int steps);
    void openFileRequested(const QString &path);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void changeEvent(QEvent *event) override;
    void timerEvent(QTimerEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool event(QEvent *event) override;
    bool focusNextPrevChild(bool next) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    /// What a rendering depends on besides the block itself.
    struct SlotKey {
        qreal width = 0;
        qreal zoom = 0;
        int theme = 0;
        int listNumber = 0;
        int listDepth = 0;
        /// Starting equation number for display math blocks (0 when disabled or unused).
        int mathNumber = 0;
        /// Context ID of m_mathLabels for blocks containing \ref/\eqref (0 otherwise).
        quint64 mathLabels = 0;
        /// For the block with the caret: what it reveals, and text being composed.
        QString reveal;
        bool operator==(const SlotKey &) const = default;
    };
    struct Slot {
        std::shared_ptr<RenderedBlock> render;
        SlotKey key;
        int imageGeneration = 0;
        /// When the rendering was last asked for, to drop the least recently used.
        quint64 lastUse = 0;
    };
    /// What the editor keeps of every block's place in the document. Only the
    /// blocks near the screen (and the caret) are laid out; the others keep a
    /// height, measured when they were last laid out or else estimated.
    struct Geometry {
        quint64 revision = 0;
        BlockKind kind = BlockKind::Paragraph;
        int blankAfter = 1;
        qreal height = -1;
        qreal marginTop = 0;
        qreal marginBottom = 0;
        int listNumber = 1;
        int listDepth = 0;
        /// Running equation number entering this block (1 + equations used before it).
        int mathNumber = 1;
        int mathEquationsUsed = 0;
        QList<MathBlockLabel> mathLabels;
        bool hasMathRef = false;
        /// The height is that of a layout at the current width, zoom and theme, not a guess.
        bool measured = false;
        bool hasImages = false;
        bool toc = false;
        bool definesReference = false;
    };
    /// The view's position: a block and the distance from its top to the top
    /// of the view. Kept while heights above it change, so nothing moves.
    struct ScrollAnchor {
        int block = 0;
        qreal offset = 0;
    };
    struct LayoutKey {
        qreal width = 0;
        qreal zoom = 0;
        int fonts = 0;
        bool operator==(const LayoutKey &) const = default;
    };
    struct Snapshot {
        QList<Block> blocks;
        Pos caret;
        Pos anchor;
        quint64 revision = 0;
    };
    enum class EditKind { None, Typing, Deleting, Other };

    // Layout
    void relayout();
    /// Brings m_geometry in line with m_blocks after edits, and with the width, zoom and theme.
    void syncGeometry();
    void renumberLists(int from, int to);
    void renumberMath(int from, int changedEnd, bool labelsDirty);
    void rebuildMathLabels();
    void ensureRendered(int index);
    SlotKey slotKey(int index) const;
    /// Lays a block out if needed and takes its height as measured.
    RenderedBlock *render(int index);
    qreal columnLeft() const;
    qreal columnWidth() const;
    qreal gapBefore(int index) const;
    void ensureYs() const;
    qreal blockY(int index) const;
    /// The block whose extent (the gap above it included) holds a content y.
    int anchorIndexAt(qreal contentY) const;
    void captureAnchor();
    /// Sets the scroll range, and the position from the anchor.
    void applyAnchor();
    /// Lays out the blocks on screen and a screen above and below it.
    void layoutViewport();
    /// Measures the blocks within a screen of `block`, before scrolling to it.
    void measureAround(int block);
    void trimRenders();
    int blockAtY(qreal contentY) const;
    Pos positionAt(const QPoint &viewportPoint);
    QRectF caretRectInViewport() const;
    void ensureCaretVisible();
    void updateCaret();
    void collectReferences();
    int parentIndent(int index) const;
    void applyPreedit(RenderedBlock *render);
    /// Whether a point of a block (in its coordinates) is on a picture, and the
    /// source range of the picture's description if so.
    bool imageDescriptionAt(int index, const QPointF &local, Segment &description);

    // Positions
    Pos clamp(Pos pos, bool forward = true) const;
    Pos firstPos(int block) const;
    Pos lastPos(int block) const;
    Pos nextChar(Pos pos) const;
    Pos previousChar(Pos pos) const;
    Pos nextWord(Pos pos) const;
    Pos previousWord(Pos pos) const;
    Pos lineStart(Pos pos);
    Pos lineEnd(Pos pos);
    bool verticalTarget(Pos from, int direction, Pos &to);
    void moveCaret(Pos to, bool extend);
    Pos docStart() const { return firstPos(0); }
    Pos docEnd() const { return lastPos(int(m_blocks.size()) - 1); }
    std::pair<Pos, Pos> selectionRange() const;
    /// A range across blocks, widened to whole code blocks where it covers all their code.
    std::pair<Pos, Pos> withHiddenFences(Pos from, Pos to) const;

    // Editing primitives
    void beginEdit(EditKind kind);
    void endEdit();
    Snapshot snapshot() const;
    void restore(const Snapshot &state);
    void touch(Block &block);
    /// Parses a block again after its text changed; may split it.
    void reparse(int index);
    void replaceRange(Pos from, Pos to, const QString &text);
    void removeBlock(int index);
    void insertBlockAt(int index, const Block &block);
    void insertText(const QString &text);
    void backspace(bool word);
    void deleteForward(bool word);
    void enter();
    void tableEnter();
    void softBreak();
    void tab(bool backwards);
    void toggleWrap(const QString &marker, InlineType type);
    void toggleTask(int block);
    void setListIndent(int block, int indent);
    void pasteMime(const QMimeData *mime, bool plain);
    QString imageMarkdownFor(const QString &path) const;
    void placeNewBlock(const Block &block, int caretOffset);

    // Painting
    void paintBlock(QPainter &painter, int index, const QPointF &origin, const QRect &clip);

    QList<Block> m_blocks;
    QHash<quint64, Slot> m_renders;
    quint64 m_useClock = 0;
    QBasicTimer m_trimTimer;
    QList<Geometry> m_geometry;
    /// Top of each block; valid below m_ysValid.
    mutable QList<qreal> m_ys;
    mutable int m_ysValid = 0;
    mutable qreal m_contentHeight = 0;
    HeightEstimator m_estimator;
    LayoutKey m_layoutKey;
    int m_geometryTheme = 0;
    int m_geometryImages = 0;
    int m_fontGeneration = 1;
    int m_tocCount = 0;
    quint64 m_caretRevision = 0;
    int m_caretIndex = 0;
    ScrollAnchor m_viewAnchor;
    /// Set while the editor itself moves the scroll bar.
    bool m_settingScroll = false;
    /// Above zero while measuring a batch of blocks; the anchor is applied after.
    int m_batch = 0;
    bool m_heightsChanged = false;

    Pos m_caret;
    Pos m_anchor;
    qreal m_preferredX = -1;
    bool m_caretVisible = true;
    QBasicTimer m_blink;
    QString m_preedit;
    int m_preeditCursor = 0;

    QList<Snapshot> m_undo;
    QList<Snapshot> m_redo;
    EditKind m_lastEdit = EditKind::None;
    Pos m_lastEditCaret;
    QElapsedTimer m_editTimer;
    quint64 m_revision = 1;
    quint64 m_savedRevision = 1;
    bool m_wasModified = false;

    EditorTheme m_theme;
    int m_themeGeneration = 1;
    int m_imageGeneration = 1;
    qreal m_zoom = 1.0;
    QString m_baseDir;
    bool m_preferRelativeImages = true;
    bool m_autoNumberMath = false;
    MathLabels m_mathLabels;
    quint64 m_mathLabelsContext = 0;
    int m_mathLabelBlockCount = 0;
    LinkReferences m_references;
    ImageStore *m_images = nullptr;
    bool m_focusMode = false;
    bool m_typewriter = false;

    // Mouse
    bool m_dragging = false;
    int m_clickCount = 0;
    QElapsedTimer m_lastClick;
    QPoint m_lastClickPos;
    Pos m_selectionOrigin;
    QPoint m_lastMousePos;
    QBasicTimer m_autoScroll;

    // Find
    QRegularExpression m_searchExpression;
    FindOptions m_searchOptions;
    QList<Segment> matchesIn(int block) const;

    ImageSaver m_imageSaver;
    ImagePathMapper m_imagePathMapper;
    std::function<void(QMenu *, const QPoint &)> m_contextMenu;
    std::function<QString(const QString &)> m_htmlForCopy;
    std::function<void(QMenu *)> m_tableMenu;
    QList<TocEntry> m_toc;

    // Widgets over the document for the block with the caret.
    /// Places (or hides) the code language field and the table toolbar.
    void updateOverlays();
    CodeLanguageField *m_languageField = nullptr;
    TableToolBar *m_tableBar = nullptr;
    /// Whether the block with the caret shows its syntax: not while the window is inactive, as in Typora.
    bool m_reveal = true;
};

} // namespace ot
